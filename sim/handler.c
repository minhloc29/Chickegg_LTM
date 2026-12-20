/**
 * @file sim/handler.c
 * @brief Xử lý giao thức phía thiết bị (server): nhận 1 dòng lệnh, trả 1 dòng
 *        phản hồi, và chạy "nhịp 1 giây" của mô phỏng.
 *
 * Luồng chung của mọi lệnh (trừ CONNECT):
 *
 *     dòng lệnh ──► tách động từ ──► cmd_xxx()
 *                                      │
 *                                      ├─ 400  cú pháp sai
 *                                      ├─ 404  không có thiết bị đó
 *                                      ├─ 402  token không hợp lệ     (auth_device)
 *                                      └─ xử lý riêng của từng lệnh ► 1xx thành công / 4xx lỗi
 *
 * Mỗi lệnh có ý nghĩa đều được ghi vào logs/<id>.log (xem log_event()).
 */
#include "sim/handler.h"

#include "common/net.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ======================================================================
 *  GHI LOG
 * ====================================================================== */

/** Ghi giờ hiện tại dạng "2026-12-20 10:15:03" vào out. */
static void nowstr(char *out, size_t sz)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(out, sz, "%04d-%02d-%02d %02d:%02d:%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
}

/** Đổi mã phản hồi thành câu giải thích ngắn để dòng log tự đọc được. */
static const char *code_text(int code)
{
    switch (code) {
    case 100: return "dang nhap OK, da cap token";
    case 110: return "doi mat khau OK, huy moi token";
    case 120: return "doc thong tin OK";
    case 130: return "bat/tat nguon OK";
    case 140: return "cai dat thong so OK";
    case 150: return "chuyen sang AUTO OK";
    case 160: return "dieu khien OK";
    case 401: return "SAI mat khau";
    case 402: return "token khong hop le";
    case 405: return "khong ho tro cho loai thiet bi nay";
    case 406: return "gia tri khong hop le";
    case 407: return "thiet bi dang tat";
    default:  return "tu dong theo luat";   /* code 0: sự kiện do hệ thống tự chạy */
    }
}

/**
 * @brief Ghi 1 dòng vào logs/<id thiết bị>.log
 *
 * Dạng một dòng log (các cột canh thẳng hàng, tách bằng khoảng trắng):
 *
 *   2026-12-20 10:15:03  app=app00001  POWER       130  bat/tat nguon OK | OFF
 *   └───── thời gian ────┘ └─ ai gọi ─┘ └─ sự kiện ─┘ └mã┘ └─ ý nghĩa ──┘  └ chi tiết
 *
 *   - ai gọi : app_id của controller; "?" nếu token sai; "auto" nếu do hệ
 *              thống tự chạy (AUTO / lịch hẹn giờ).
 *   - mã     : mã phản hồi gửi cho client; "-" với sự kiện tự động.
 *   - chi tiết (tùy chọn): giá trị đã đặt, hoặc lý do tự bật/tắt.
 *
 * @param st     trạng thái server (lấy thư mục log)
 * @param d      thiết bị phát sinh sự kiện
 * @param app    app_id người gọi, NULL nghĩa là "auto"
 * @param event  tên sự kiện, vd "CONNECT", "AUTO-START"
 * @param code   mã phản hồi (0 = sự kiện tự động, không có mã)
 * @param detail thông tin thêm, NULL nếu không có
 */
static void log_event(const struct sim_state *st, const struct device *d,
                      const char *app, const char *event, int code,
                      const char *detail)
{
    char path[512], ts[32], codestr[8], line[256];
    nowstr(ts, sizeof ts);
    if (code > 0)
        snprintf(codestr, sizeof codestr, "%d", code);
    else
        snprintf(codestr, sizeof codestr, "-");
    snprintf(line, sizeof line, "app=%-8s  %-10s  %3s  %s%s%s",
             app ? app : "auto", event, codestr, code_text(code),
             (detail && detail[0]) ? " | " : "", detail ? detail : "");

    /* in ra màn hình server (bỏ INFO vì quá nhiều) */
    if (st->echo && strcmp(event, "INFO") != 0)
        fprintf(stderr, "%s  %-7s %s  %s\n", ts + 11, dtype_name(d->type),
                d->id, line);

    snprintf(path, sizeof path, "%s/%s.log", st->logdir, d->id);
    FILE *f = fopen(path, "a");
    if (f == NULL)
        return;
    fprintf(f, "%s  %s\n", ts, line);
    fclose(f);
}

/* ======================================================================
 *  TIỆN ÍCH DÙNG CHUNG CHO CÁC LỆNH
 * ====================================================================== */

/**
 * @brief Tìm app_id đã đăng nhập bằng token này trên thiết bị.
 * @return app_id, hoặc NULL nếu token không thuộc thiết bị (token sai/hết hạn).
 */
static const char *token_app(const struct device *d, const char *tok)
{
    int i;
    for (i = 0; i < d->ntoks; i++)
        if (strcmp(d->toks[i].tok, tok) == 0)
            return d->toks[i].app;
    return NULL;
}

/** Tìm thiết bị theo id (8 ký tự hex). NULL nếu không có. */
static struct device *find_dev(struct sim_state *st, const char *id)
{
    int i;
    for (i = 0; i < st->ndev; i++)
        if (strcmp(st->devs[i].id, id) == 0)
            return &st->devs[i];
    return NULL;
}

/**
 * @brief Gửi 1 dòng phản hồi (tự thêm "\r\n") cho client, kiểu printf.
 *        Ví dụ: reply(fd, "%d %s", 140, "OK") gửi "140 OK\r\n".
 */
static void reply(int fd, const char *fmt, ...)
{
    char out[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out, sizeof out, fmt, ap);
    va_end(ap);
    strncat(out, "\r\n", sizeof out - strlen(out) - 1);
    send_all(fd, out);
}

/**
 * @brief Kiểm tra "thiết bị có tồn tại và token có hợp lệ không" - bước mở đầu
 *        chung của mọi lệnh có token (PASSWD, INFO, POWER, SET, MODE, ACT).
 *
 * Nếu lỗi thì hàm tự trả lời client (404 hoặc 402) và ghi log 402, nên nơi
 * gọi chỉ cần `return` khi hàm trả 0.
 *
 * @param event tên lệnh, dùng để ghi log khi token sai
 * @param[out] dp  thiết bị tìm được
 * @param[out] app app_id gắn với token
 * @return 1 nếu hợp lệ, 0 nếu đã trả lỗi cho client
 */
static int auth_device(struct sim_state *st, int fd, const char *devid,
                       const char *tok, const char *event,
                       struct device **dp, const char **app)
{
    struct device *d = find_dev(st, devid);
    if (d == NULL) {
        reply(fd, "404 unknown device");
        return 0;
    }
    const char *a = token_app(d, tok);
    if (a == NULL) {
        log_event(st, d, "?", event, 402, NULL);
        reply(fd, "402 bad token");
        return 0;
    }
    *dp = d;
    *app = a;
    return 1;
}

/** 1 nếu thiết bị là loại "điều khiển được bằng AUTO" (FAN/HEATER/MIST). */
static int is_climate(const struct device *d)
{
    return d->type == DT_FAN || d->type == DT_HEATER || d->type == DT_MIST;
}

/**
 * @brief Lưu token mới cho app; nếu app đã có token thì thay, nếu đầy
 *        (MAX_TOKENS) thì bỏ token cũ nhất.
 */
static void put_token(struct device *d, const char *app, const char *tok)
{
    int i;
    for (i = 0; i < d->ntoks; i++)
        if (strcmp(d->toks[i].app, app) == 0) {
            strncpy(d->toks[i].tok, tok, TOKEN_HEX);
            d->toks[i].tok[TOKEN_HEX] = '\0';
            return;
        }
    if (d->ntoks >= MAX_TOKENS) {
        memmove(&d->toks[0], &d->toks[1],
                sizeof d->toks[0] * (MAX_TOKENS - 1));
        d->ntoks = MAX_TOKENS - 1;
    }
    strncpy(d->toks[d->ntoks].app, app, APP_ID_HEX);
    d->toks[d->ntoks].app[APP_ID_HEX] = '\0';
    strncpy(d->toks[d->ntoks].tok, tok, TOKEN_HEX);
    d->toks[d->ntoks].tok[TOKEN_HEX] = '\0';
    d->ntoks++;
}

/* ======================================================================
 *  TỪNG LỆNH CỦA GIAO THỨC
 *  Mỗi hàm nhận `arg` = phần còn lại của dòng sau động từ.
 * ====================================================================== */

/**
 * CONNECT <dev_id> <app_id> <mật khẩu>
 * Đăng nhập. Đúng mật khẩu → cấp token ngẫu nhiên 32 hex và trả luôn thông tin
 * thiết bị: "100 <token> <info>". Sai mật khẩu → 401. Không cần token.
 */
static void cmd_connect(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], app[APP_ID_HEX + 1], pass[PASS_MAX + 1];
    if (sscanf(arg, "%8s %8s %32s", devid, app, pass) < 3) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d = find_dev(st, devid);
    if (d == NULL) {
        reply(fd, "404 unknown device");
        return;
    }
    if (strcmp(d->pass, pass) != 0) {
        log_event(st, d, app, "CONNECT", 401, NULL);
        reply(fd, "401 wrong password");
        return;
    }
    char tok[TOKEN_HEX + 1];
    random_hex(tok, TOKEN_HEX / 2);
    put_token(d, app, tok);
    char info[512];
    dev_info(d, info, sizeof info);
    log_event(st, d, app, "CONNECT", 100, NULL);
    reply(fd, "100 %s %s", tok, info);
}

/**
 * PASSWD <dev_id> <token> <mật khẩu cũ> <mật khẩu mới>
 * Đổi mật khẩu (4-32 ký tự, không dấu cách). Thành công thì HỦY MỌI TOKEN của
 * thiết bị, mọi controller phải CONNECT lại bằng mật khẩu mới.
 */
static void cmd_passwd(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], tok[TOKEN_HEX + 1];
    char old[PASS_MAX + 1], nw[PASS_MAX + 1];
    if (sscanf(arg, "%8s %32s %32s %32s", devid, tok, old, nw) < 4) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d;
    const char *app;
    if (!auth_device(st, fd, devid, tok, "PASSWD", &d, &app))
        return;
    if (strcmp(d->pass, old) != 0) {
        log_event(st, d, app, "PASSWD", 401, NULL);
        reply(fd, "401 wrong password");
        return;
    }
    if (strlen(nw) < 4 || strchr(nw, ' ') != NULL) {
        reply(fd, "406 bad value");
        return;
    }
    strncpy(d->pass, nw, PASS_MAX);
    d->pass[PASS_MAX] = '\0';
    dev_drop_other_tokens(d);
    st->dirty = 1;
    log_event(st, d, app, "PASSWD", 110, NULL);
    reply(fd, "110 OK");
}

/** INFO <dev_id> <token> - đọc trạng thái hiện tại: "120 <info>". */
static void cmd_info(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], tok[TOKEN_HEX + 1];
    if (sscanf(arg, "%8s %32s", devid, tok) < 2) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d;
    const char *app;
    if (!auth_device(st, fd, devid, tok, "INFO", &d, &app))
        return;
    char info[512];
    dev_info(d, info, sizeof info);
    log_event(st, d, app, "INFO", 120, NULL);
    reply(fd, "120 %s", info);
}

/** POWER <dev_id> <token> ON|OFF - bật/tắt nguồn. Tắt thì thiết bị dừng chạy. */
static void cmd_power(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], tok[TOKEN_HEX + 1], onoff[8];
    if (sscanf(arg, "%8s %32s %7s", devid, tok, onoff) < 3 ||
        (strcmp(onoff, "ON") != 0 && strcmp(onoff, "OFF") != 0)) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d;
    const char *app;
    if (!auth_device(st, fd, devid, tok, "POWER", &d, &app))
        return;
    d->power = (strcmp(onoff, "ON") == 0) ? 1 : 0;
    if (!d->power)
        d->running = 0;
    st->dirty = 1;
    log_event(st, d, app, "POWER", 130, onoff);
    reply(fd, "130 OK");
}

/**
 * SET <dev_id> <token> k=v [k=v ...] - đổi thông số (ngưỡng, lịch, lượng...).
 *
 * "Nguyên tử": thử áp tất cả cặp k=v lên một BẢN SAO; chỉ khi tất cả hợp lệ
 * mới ghi đè thiết bị thật. Một cặp sai thì không cặp nào được áp dụng.
 * Chú ý: ràng buộc kiểm tra theo từng cặp nên THỨ TỰ quan trọng
 * (vd tmax=35 tp1=32 được, tp1=32 tmax=35 bị 406 nếu tmax cũ thấp hơn 32).
 */
static void cmd_set(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], tok[TOKEN_HEX + 1];
    int consumed = 0;
    if (sscanf(arg, "%8s %32s%n", devid, tok, &consumed) < 2) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d;
    const char *app;
    if (!auth_device(st, fd, devid, tok, "SET", &d, &app))
        return;

    const char *p = arg + consumed;      /* phần "k=v k=v ..." */
    while (*p == ' ')
        p++;
    if (*p == '\0') {
        reply(fd, "400 syntax");
        return;
    }

    struct device tmp = *d;              /* bản sao để thử */
    char *copy = strdup(p);
    if (copy == NULL) {
        reply(fd, "400 syntax");
        return;
    }
    char *save = NULL;
    int badcode = 0, nk = 0;
    char *tk = strtok_r(copy, " ", &save);
    while (tk && nk < 16) {
        int rc = dev_set(&tmp, tk);
        if (rc != 0 && badcode == 0)
            badcode = rc;                /* nhớ lỗi đầu tiên */
        nk++;
        tk = strtok_r(NULL, " ", &save);
    }
    free(copy);

    if (badcode) {
        log_event(st, d, app, "SET", badcode, p);
        reply(fd, "%d %s", badcode,
              badcode == 405 ? "unsupported for type" : "bad value");
        return;
    }
    *d = tmp;                            /* tất cả hợp lệ: ghi đè thật */
    st->dirty = 1;
    log_event(st, d, app, "SET", 140, p);
    reply(fd, "140 OK");
}

/** MODE <dev_id> <token> AUTO - FAN/HEATER/MIST quay lại chế độ tự động. */
static void cmd_mode(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], tok[TOKEN_HEX + 1], md[16];
    if (sscanf(arg, "%8s %32s %15s", devid, tok, md) < 3) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d;
    const char *app;
    if (!auth_device(st, fd, devid, tok, "MODE", &d, &app))
        return;
    if (!is_climate(d)) {
        reply(fd, "405 unsupported for type");
        return;
    }
    if (strcmp(md, "AUTO") != 0) {
        reply(fd, "406 bad value");
        return;
    }
    d->mode = 1;
    st->dirty = 1;
    log_event(st, d, app, "MODE", 150, "AUTO");
    reply(fd, "150 OK");
}

/**
 * ACT <dev_id> <token> <hành động> [số lượng] - điều khiển trực tiếp.
 *   - FAN/HEATER/MIST : START | STOP  (chuyển sang MANUAL)
 *   - FEEDER/DRINKER  : NOW [số lượng] (cho ăn/uống ngay; mặc định w hoặc vw)
 * Thiết bị đang tắt nguồn thì trả 407.
 */
static void cmd_act(struct sim_state *st, int fd, const char *arg)
{
    char devid[DEVICE_ID_HEX + 1], tok[TOKEN_HEX + 1], act[8];
    char amount[32] = "";
    if (sscanf(arg, "%8s %32s %7s %31s", devid, tok, act, amount) < 3) {
        reply(fd, "400 syntax");
        return;
    }
    struct device *d;
    const char *app;
    if (!auth_device(st, fd, devid, tok, "ACT", &d, &app))
        return;
    if (!d->power) {
        log_event(st, d, app, "ACT", 407, act);
        reply(fd, "407 device is off");
        return;
    }
    if (is_climate(d)) {
        if (strcmp(act, "START") == 0) {
            d->running = 1;
            d->mode = 0;
        } else if (strcmp(act, "STOP") == 0) {
            d->running = 0;
            d->mode = 0;
        } else {
            reply(fd, "406 bad value");
            return;
        }
        st->dirty = 1;
        log_event(st, d, app, "ACT", 160, act);
        reply(fd, "160 OK");
        return;
    }
    if (d->type == DT_FEEDER || d->type == DT_DRINKER) {
        if (strcmp(act, "NOW") != 0) {
            reply(fd, "406 bad value");
            return;
        }
        double amt = (d->type == DT_FEEDER) ? d->w : d->vw;
        if (amount[0] != '\0') {
            char *end = NULL;
            amt = strtod(amount, &end);
            if (end == amount || *end != '\0' || amt < 0) {
                reply(fd, "406 bad value");
                return;
            }
        }
        d->total += amt;
        st->dirty = 1;              /* total phải được lưu */
        char detail[48];
        snprintf(detail, sizeof detail, "NOW amount=%.3f", amt);
        log_event(st, d, app, "ACT", 160, detail);
        reply(fd, "160 OK");
        return;
    }
    reply(fd, "405 unsupported for type");
}

/* ======================================================================
 *  ĐIỂM VÀO: ĐỌC ĐỘNG TỪ RỒI GỌI ĐÚNG HÀM
 * ====================================================================== */

void handle_line(struct sim_state *st, int fd, char *cmd)
{
    static const struct {
        const char *verb;
        void (*fn)(struct sim_state *, int, const char *);
    } table[] = {
        { "CONNECT", cmd_connect }, { "PASSWD", cmd_passwd },
        { "INFO",    cmd_info    }, { "POWER",  cmd_power  },
        { "SET",     cmd_set     }, { "MODE",   cmd_mode   },
        { "ACT",     cmd_act     },
    };
    char verb[8];       /* động từ: tối đa 7 ký tự */
    int consumed = 0;   /* %n: số ký tự đã đọc, để biết phần "tham số" bắt đầu từ đâu */

    if (sscanf(cmd, "%7s%n", verb, &consumed) < 1) {
        reply(fd, "400 syntax");
        return;
    }
    char arg[480];
    strncpy(arg, cmd + consumed, sizeof arg - 1);
    arg[sizeof arg - 1] = '\0';
    const char *a = arg;
    while (*a == ' ')
        a++;

    size_t i;
    for (i = 0; i < sizeof table / sizeof table[0]; i++)
        if (strcmp(verb, table[i].verb) == 0) {
            table[i].fn(st, fd, a);
            return;
        }
    reply(fd, "400 syntax");
}

/* ======================================================================
 *  NHỊP MÔ PHỎNG MỖI GIÂY
 * ====================================================================== */

/**
 * @brief Tự bật/tắt FAN/HEATER/MIST theo ngưỡng (chỉ khi đang ở chế độ AUTO).
 *
 * Dùng "trễ" (hysteresis) để không bật-tắt liên tục quanh một ngưỡng:
 *   FAN    : bật khi T > tmax,  tắt khi T <= tp1
 *   HEATER : bật khi T < tmin,  tắt khi T >= tp2
 *   MIST   : bật khi H < hmin,  tắt khi H >= hp
 */
static void auto_climate(struct sim_state *st, struct device *d,
                         double temp, double hum)
{
    char why[64];
    int was = d->running;

    why[0] = '\0';
    if (d->type == DT_FAN) {
        if (temp > d->tmax && !d->running) {
            d->running = 1;
            snprintf(why, sizeof why, "temp=%.1f > tmax=%.1f", temp, d->tmax);
        } else if (temp <= d->tp1 && d->running) {
            d->running = 0;
            snprintf(why, sizeof why, "temp=%.1f <= tp1=%.1f", temp, d->tp1);
        }
    } else if (d->type == DT_HEATER) {
        if (temp < d->tmin && !d->running) {
            d->running = 1;
            snprintf(why, sizeof why, "temp=%.1f < tmin=%.1f", temp, d->tmin);
        } else if (temp >= d->tp2 && d->running) {
            d->running = 0;
            snprintf(why, sizeof why, "temp=%.1f >= tp2=%.1f", temp, d->tp2);
        }
    } else { /* MIST */
        if (hum < d->hmin && !d->running) {
            d->running = 1;
            snprintf(why, sizeof why, "hum=%.1f < hmin=%.1f", hum, d->hmin);
        } else if (hum >= d->hp && d->running) {
            d->running = 0;
            snprintf(why, sizeof why, "hum=%.1f >= hp=%.1f", hum, d->hp);
        }
    }
    if (d->running != was)
        log_event(st, d, NULL, d->running ? "AUTO-START" : "AUTO-STOP", 0, why);
}

/**
 * @brief FEEDER/DRINKER: tới giờ hẹn thì tự cho ăn/uống, mỗi mốc 1 lần/ngày.
 *        `fired_day` nhớ ngày mô phỏng đã chạy mốc đó để không chạy lặp.
 */
static void auto_schedule(struct sim_state *st, struct device *d, int simday)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    int now = tm.tm_hour * 60 + tm.tm_min;   /* phút trong ngày */
    int s;
    for (s = 0; s < d->nsched; s++) {
        if (d->sched[s] == now && d->fired_day[s] != simday) {
            double amt = (d->type == DT_FEEDER) ? d->w : d->vw;
            char detail[48];
            d->fired_day[s] = simday;
            d->total += amt;
            st->dirty = 1;           /* total phải được lưu */
            snprintf(detail, sizeof detail, "%02d:%02d amount=%.3f",
                     now / 60, now % 60, amt);
            log_event(st, d, NULL, "SCHEDULE", 0, detail);
        }
    }
}

void sim_tick(struct sim_state *st, double *temp, double *hum, int simday)
{
    int i;
    for (i = 0; i < st->ndev; i++) { // loop tất cả các thiết bị, update mỗi 1 giây mô phỏng thực
        struct device *d = &st->devs[i];
        if (d->type == DT_EGG && d->power && (random() % 100) == 0)
            d->eggs++;                       /* thỉnh thoảng có thêm 1 trứng */
        if (!d->power)
            continue;
        if (is_climate(d) && d->mode)
            auto_climate(st, d, *temp, *hum);
        if (d->type == DT_FEEDER || d->type == DT_DRINKER)
            auto_schedule(st, d, simday);
    }
}
