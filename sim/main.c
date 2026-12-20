/**
 * @file sim/main.c
 * @brief `farm_sim` - chương trình mô phỏng thiết bị chuồng gà (server).
 *
 * Chạy MỘT luồng, dùng poll() chờ cùng lúc:
 *   - UDP 5555 : nhận "SCAN <app_id>", trả "DEVICE <id> <loại> <cổng>"
 *   - TCP      : nhận kết nối của controller, mỗi dòng là một lệnh
 *   - stdin    : gõ lệnh chỉnh môi trường (temp/hum/egg/list)
 * và mỗi 1 giây chạy một "nhịp" mô phỏng (step_env + sim_tick).
 *
 * Cách chạy:  ./farm_sim config.txt 6000
 */
#include "sim/device.h"
#include "sim/handler.h"

#include "common/net.h"
#include "common/proto.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/** Môi trường chuồng gà dùng chung cho mọi thiết bị. */
struct env {
    double temp;   /**< nhiệt độ °C, giữ trong [-10, 60] */
    double hum;    /**< độ ẩm %,   giữ trong [0, 100] */
};

/**
 * @brief Tạo socket TCP lắng nghe ở cổng `port` (mọi địa chỉ, backlog 16,
 *        bật SO_REUSEADDR để chạy lại ngay không bị "Address in use").
 * @return fd, hoặc -1 nếu không bind được (vd cổng đang bị chiếm)
 */
static int make_listener(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = INADDR_ANY;
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0 ||
        listen(fd, 16) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/** Tạo socket UDP nhận lệnh SCAN ở cổng SCAN_PORT (5555). -1 nếu lỗi. */
static int make_udp(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(SCAN_PORT);
    a.sin_addr.s_addr = INADDR_ANY;
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/** Một kết nối TCP đang mở. Server giữ tối đa MAX_CONN kết nối cùng lúc. */
struct conn {
    int fd;              /**< socket của client */
    struct linebuf lb;   /**< bộ ghép byte -> dòng (TCP là luồng byte, không có ranh giới tin nhắn) */
    int active;          /**< 1 = ô này đang dùng */
};

/** Giờ đơn điệu (giây, kiểu double): không nhảy khi người dùng chỉnh giờ hệ thống. */
static double now_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/**
 * @brief Cập nhật môi trường 1 bước (gọi mỗi giây).
 *
 *  - FAN đang chạy: nhiệt độ -0.5;  HEATER đang chạy: +0.5
 *  - MIST đang chạy: độ ẩm + 0.5*vh;  mỗi giây độ ẩm tự giảm 0.2
 *  - cộng nhiễu ngẫu nhiên ±0.1 rồi kẹp vào khoảng cho phép
 *  - thiết bị SENSOR chép lại giá trị mới để báo cho client
 */
static void step_env(struct sim_state *st, struct env *e)
{
    int i;
    double ftemp = 0, htemp = 0, mhum = 0;
    for (i = 0; i < st->ndev; i++) {
        struct device *d = &st->devs[i];
        if (!d->power)
            continue;
        if (d->running) {
            if (d->type == DT_FAN)
                ftemp -= 0.5;
            else if (d->type == DT_HEATER)
                htemp += 0.5;
            else if (d->type == DT_MIST)
                mhum += 0.5 * d->vh;
        }
    }
    double noise = ((double)random() / (double)RAND_MAX) * 0.2 - 0.1;
    e->temp += ftemp + htemp + noise;
    if (e->temp < -10)
        e->temp = -10;
    if (e->temp > 60)
        e->temp = 60;
    double hnoise = ((double)random() / (double)RAND_MAX) * 0.2 - 0.1;
    e->hum += -0.2 + hnoise + mhum;
    if (e->hum < 0)
        e->hum = 0;
    if (e->hum > 100)
        e->hum = 100;
    /* sensor devices report the environment */
    for (i = 0; i < st->ndev; i++) {
        struct device *d = &st->devs[i];
        if (d->type == DT_SENSOR) {
            d->temp = e->temp;
            d->hum = e->hum;
        }
    }
}

/**
 * @brief Xử lý một dòng người dùng gõ vào stdin của farm_sim:
 *
 *   temp <số>  đặt nhiệt độ (kẹp -10..60)      hum <số>  đặt độ ẩm (kẹp 0..100)
 *   egg <số>   đặt số trứng cho mọi thiết bị EGG
 *   add <LOẠI> thêm thiết bị mới (id ngẫu nhiên, mật khẩu 123456); controller quét lại sẽ thấy
 *   remove <id> gỡ thiết bị khỏi mạng
 *   list       in bảng thiết bị (id, loại, nguồn, đang chạy hay dừng)
 *   (dòng khác bị bỏ qua, không báo lỗi)
 */
static void handle_stdin(struct sim_state *st, struct env *e, char *line)
{
    if (strncmp(line, "temp ", 5) == 0) {
        e->temp = atof(line + 5);
        if (e->temp < -10) e->temp = -10;
        if (e->temp > 60) e->temp = 60;
    } else if (strncmp(line, "hum ", 4) == 0) {
        e->hum = atof(line + 4);
        if (e->hum < 0) e->hum = 0;
        if (e->hum > 100) e->hum = 100;
    } else if (strncmp(line, "egg ", 4) == 0) {
        long v = atol(line + 4);
        int i;
        for (i = 0; i < st->ndev; i++)
            if (st->devs[i].type == DT_EGG)
                st->devs[i].eggs = v;
    } else if (strncmp(line, "add ", 4) == 0) {
        /* add <LOẠI>: bật thêm một thiết bị mới lên mạng (gõ hoa hay thường đều được) */
        char name[16];
        size_t k = 0;
        const char *a = line + 4;
        while (*a == ' ')
            a++;
        for (; *a && *a != ' ' && k < sizeof name - 1; a++)
            name[k++] = (char)toupper((unsigned char)*a);
        name[k] = '\0';
        enum dtype t = parse_type(name);
        int idx = (t == DT_COUNT) ? -1 : dev_add(st->devs, &st->ndev, MAX_DEV, t);
        if (t == DT_COUNT)
            printf("loi: loai '%s' khong hop le (SENSOR EGG FEEDER DRINKER FAN HEATER MIST)\n", name);
        else if (idx < 0)
            printf("loi: da du %d thiet bi\n", MAX_DEV);
        else {
            st->dirty = 1;
            printf("da them %s %s (mat khau mac dinh 123456)\n",
                   st->devs[idx].id, dtype_name(t));
        }
        fflush(stdout);
    } else if (strncmp(line, "remove ", 7) == 0) {
        /* remove <id>: gỡ một thiết bị khỏi mạng; token của nó mất theo */
        char id[DEVICE_ID_HEX + 1];
        if (sscanf(line + 7, "%8s", id) == 1 &&
            dev_remove(st->devs, &st->ndev, id) == 0) {
            st->dirty = 1;
            printf("da xoa %s\n", id);
        } else {
            printf("loi: khong co thiet bi nay\n");
        }
        fflush(stdout);
    } else if (strcmp(line, "list") == 0) {
        int i;
        for (i = 0; i < st->ndev; i++) {
            struct device *d = &st->devs[i];
            printf("%s %s power=%s %s\n", d->id, dtype_name(d->type),
                   d->power ? "ON" : "OFF",
                   (d->type == DT_FAN || d->type == DT_HEATER ||
                    d->type == DT_MIST) ?
                       (d->running ? "RUNNING" : "stopped") : "");
        }
        fflush(stdout);
    }
}

/**
 * @brief In bảng tóm tắt khi khởi động ra stderr (không lẫn với đầu ra của
 *        lệnh `list` trên stdout).
 */
static void print_banner(const struct sim_state *st, int port, const char *cfg)
{
    int i;
    fprintf(stderr, "== farm_sim ==  TCP %d | UDP %d | config=%s | logs=%s/\n",
            port, SCAN_PORT, cfg, st->logdir);
    fprintf(stderr, "   %-8s  %-8s  %-5s  %s\n", "ID", "LOAI", "NGUON", "CHE DO");
    for (i = 0; i < st->ndev; i++) {
        const struct device *d = &st->devs[i];
        fprintf(stderr, "   %-8s  %-8s  %-5s  %s\n", d->id, dtype_name(d->type),
                d->power ? "ON" : "OFF", d->mode ? "AUTO" : "MANUAL");
    }
    fprintf(stderr, "   Go tren stdin: temp <so> | hum <so> | egg <so> | add <LOAI> | remove <id> | list\n");
    fflush(stderr);
}

/**
 * @brief Điểm vào: đọc cấu hình, mở UDP+TCP, rồi chạy vòng lặp poll vô hạn.
 *
 * Mỗi vòng lặp:
 *   1. gom các fd cần theo dõi (udp, tcp, stdin, từng client) vào `pfds`
 *   2. poll() tối đa tới nhịp 1 giây kế tiếp
 *   3. xử lý fd nào có sự kiện (SCAN / accept / stdin / dữ liệu client)
 *   4. nếu đã tới nhịp: step_env + sim_tick
 *   5. nếu có thay đổi cấu hình (`dirty`): lưu config
 */
int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <config> <tcp_port>\n", argv[0]);
        return 1;
    }
    const char *cfg = argv[1];
    int port = atoi(argv[2]);
    if (port <= 0 || port > 65535) {
        fprintf(stderr, "bad port\n");
        return 1;
    }
    srandom((unsigned)(time(NULL) ^ (long)getpid()));

    struct device devs[MAX_DEV];
    int ndev = dev_load(cfg, devs, MAX_DEV);
    if (ndev < 0) {
        fprintf(stderr, "cannot load config\n");
        return 1;
    }

    char logdir[512];
    snprintf(logdir, sizeof logdir, "logs");
    mkdir(logdir, 0755);

    int tcp = make_listener(port);
    int udp = make_udp();
    if (tcp < 0 || udp < 0) {
        fprintf(stderr, "khong mo duoc cong (TCP %d hoac UDP %d dang bi chiem?)\n",
                port, SCAN_PORT);
        return 1;
    }

    struct env env = { .temp = 25.0, .hum = 60.0 };
    struct sim_state st = { .devs = devs, .ndev = ndev,
                            .logdir = logdir, .dirty = 1, .echo = 1 };


    struct conn conns[MAX_CONN];   /* mọi client đang kết nối, cố định MAX_CONN ô */
    memset(conns, 0, sizeof conns);
    print_banner(&st, port, cfg);

    double last_tick = now_mono();
    int simday = 0;
    int stdin_open = 1;
    static struct linebuf stdin_lb; /* stdin lines, same reassembly as TCP */
    lb_init(&stdin_lb);
    int i;

    /* thứ tự trong pfds: [0]=udp, [1]=tcp, [2]=stdin (nếu còn mở), rồi các client */
    struct pollfd pfds[MAX_CONN + 3];

    while(1) {
        double now = now_mono();

        int nfds = 0;
        pfds[nfds].fd = udp; 
        pfds[nfds].events = POLLIN; 
        pfds[nfds].revents = 0; 
        nfds++;

        pfds[nfds].fd = tcp; 
        pfds[nfds].events = POLLIN; 
        pfds[nfds].revents = 0; 
        nfds++;

        if (stdin_open) {
            pfds[nfds].fd = STDIN_FILENO; pfds[nfds].events = POLLIN; pfds[nfds].revents = 0; nfds++;
        }
        for (i = 0; i < MAX_CONN; i++)
            if (conns[i].active) {
                pfds[nfds].fd = conns[i].fd;
                pfds[nfds].events = POLLIN;
                pfds[nfds].revents = 0;
                nfds++;
            }

        /* chờ tới nhịp 1 giây kế tiếp: timeout = (last_tick + 1 - now) ms, kẹp trong [0, 1000] */
        int timeout = (int)((last_tick + 1.0 - now) * 1000.0);
        if (timeout < 0)
            timeout = 0;
        if (timeout > 1000)
            timeout = 1000;

        int pr = poll(pfds, (nfds_t)nfds, timeout);

        if (pr > 0) {
            if (pfds[0].revents & POLLIN) {
                char buf[300];
                struct sockaddr_in src;
                socklen_t sl = sizeof src;
                ssize_t r = recvfrom(udp, buf, sizeof buf - 1, 0,
                                    (struct sockaddr *)&src, &sl);
                if (r > 0) {
                    buf[r] = '\0';
                    buf[strcspn(buf, "\r\n")] = '\0';
                    if (strncmp(buf, "SCAN ", 5) == 0) {
                        int di;
                        for (di = 0; di < st.ndev; di++) {
                            char out[128];
                            snprintf(out, sizeof out, "DEVICE %s %s %d",
                                     st.devs[di].id, dtype_name(st.devs[di].type),
                                     port);
                            sendto(udp, out, strlen(out), 0,
                                   (struct sockaddr *)&src, sl);
                        }
                    }
                }
            }

            /* có client mới xin kết nối TCP */
            if (pfds[1].revents & POLLIN) {
                int c = accept(tcp, NULL, NULL);   /* c >= 0: fd mới; -1: lỗi */
                if (c >= 0) {
                    /* chuyển sang non-blocking để một client chậm không làm treo cả server */
                    int fl = fcntl(c, F_GETFL, 0);
                    if (fl >= 0)
                        fcntl(c, F_SETFL, fl | O_NONBLOCK);
                    int used = -1;
                    for (i = 0; i < MAX_CONN; i++)
                        if (!conns[i].active) { used = i; break; }
                    if (used < 0) {
                        close(c);        /* hết ô (64 kết nối): từ chối */
                    } else {
                        conns[used].fd = c;
                        conns[used].active = 1;
                        lb_init(&conns[used].lb);
                    }
                }
            }
            if (stdin_open && (pfds[2].revents & (POLLIN | POLLHUP))) {
                /* read() + linebuf instead of fgets: fgets keeps extra lines
                   in stdio's buffer where poll cannot see them, so a second
                   line arriving in the same chunk would wait for the next one */
                char buf[512], line[512];
                ssize_t r = read(STDIN_FILENO, buf, sizeof buf);
                if (r <= 0) {
                    stdin_open = 0;
                } else {
                    int gl;
                    if (lb_feed(&stdin_lb, buf, (size_t)r))
                        lb_init(&stdin_lb); /* absurdly long line: drop it */
                    while ((gl = lb_getline(&stdin_lb, line, sizeof line)) > 0)
                        handle_stdin(&st, &env, line);
                    if (gl < 0)
                        lb_init(&stdin_lb);
                }
            }
            int base = stdin_open ? 3 : 2;
            int idx = base;
            for (i = 0; i < MAX_CONN; i++) {
                if (!conns[i].active)
                    continue;
                int pidi = idx++;
                if (!(pfds[pidi].revents & (POLLIN | POLLHUP | POLLERR)))
                    continue;
                for (;;) {
                    char buf[2048];
                    ssize_t r = recv(conns[i].fd, buf, sizeof buf, 0);
                    if (r < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK)
                            break; /* drained; wait for next poll event */
                        conns[i].active = 0;
                        close(conns[i].fd);
                        conns[i].fd = -1;
                        break;
                    }
                    if (r == 0) {
                        conns[i].active = 0;
                        close(conns[i].fd);
                        conns[i].fd = -1;
                        break;
                    }
                    if (lb_feed(&conns[i].lb, buf, (size_t)r)) {
                        send_all(conns[i].fd, "413 line too long\r\n");
                        conns[i].active = 0;
                        close(conns[i].fd);
                        conns[i].fd = -1;
                        break;
                    }
                    char cmd[512];
                    int gl;
                    while ((gl = lb_getline(&conns[i].lb, cmd, sizeof cmd)) > 0)
                        handle_line(&st, conns[i].fd, cmd);
                    if (gl < 0) {
                        send_all(conns[i].fd, "413 line too long\r\n");
                        conns[i].active = 0;
                        close(conns[i].fd);
                        conns[i].fd = -1;
                        break;
                    }
                }
            }
        }

        now = now_mono();
        if (now >= last_tick + 1.0) {
            simday = (int)(now / 86400.0);
            last_tick = now;
            step_env(&st, &env);
            sim_tick(&st, &env.temp, &env.hum, simday);
        }

        if (st.dirty) {
            st.dirty = 0;
            dev_save(cfg, st.devs, st.ndev);
        }
    }
}
