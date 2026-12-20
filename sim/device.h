#ifndef SIM_DEVICE_H
#define SIM_DEVICE_H

#include <stddef.h>

#include "common/proto.h"

/** Loại thiết bị. DT_COUNT = "không hợp lệ" / số loại. */
enum dtype {
    DT_SENSOR = 0, DT_EGG, DT_FEEDER, DT_DRINKER, DT_FAN, DT_HEATER, DT_MIST,
    DT_COUNT
};

/** Một phiên đăng nhập: app nào đang giữ token nào (chỉ lưu trong RAM). */
struct token_pair {
    char app[APP_ID_HEX + 1];
    char tok[TOKEN_HEX + 1];
};

/**
 * @brief Toàn bộ trạng thái của 1 thiết bị mô phỏng.
 *
 * Chỉ các trường hợp với `type` mới được dùng, ví dụ FAN dùng tmax/tp1,
 * FEEDER dùng w/sched/total.
 */
struct device {
    char id[DEVICE_ID_HEX + 1];
    enum dtype type;
    char pass[PASS_MAX + 1];
    int  power;    /* 1 on, 0 off */
    int  mode;     /* 1 AUTO, 0 MANUAL */
    int  running;  /* FAN/HEATER/MIST current running state */

    /* scalars (only those relevant to the type are used) */
    double w, vw, vh;
    double tmax, tp1, tmin, tp2, hmin, hp;
    double total;                /* ro: dispensed (FEEDER/DRINKER) */
    double temp, hum;            /* SENSOR-reported env */
    long   eggs;                 /* EGG tray count */

    int    sched[MAX_SCHED];     /* minutes-of-day, -1 unused */
    int    nsched;
    int    fired_day[MAX_SCHED]; /* sim day a slot last fired */

    struct token_pair toks[MAX_TOKENS];
    int ntoks;
};

/** Tên loại thiết bị, vd DT_FAN -> "FAN". Trả "?" nếu loại không hợp lệ. */
const char *dtype_name(enum dtype t);

/** Ngược lại với dtype_name: "FAN" -> DT_FAN. Trả DT_COUNT nếu tên lạ. */
enum dtype  parse_type(const char *s);

/**
 * @brief Đọc danh sách thiết bị từ file cấu hình (mỗi dòng một thiết bị:
 *        `<id> <LOẠI> <mật khẩu> ON|OFF AUTO|MANUAL [k=v ...]`).
 *
 * Dòng trống, dòng bắt đầu bằng '#', dòng thiếu trường hoặc loại lạ bị bỏ qua.
 * Nếu file không có hoặc không có dòng hợp lệ nào thì tự tạo cấu hình mẫu:
 * 2 thiết bị mỗi loại (14 cái; 7 cái đầu theo đúng thứ tự enum dtype).
 *
 * @param path đường dẫn file cấu hình
 * @param devs mảng đích
 * @param max  sức chứa tối đa của `devs`
 * @return số thiết bị đã nạp
 */
int  dev_load(const char *path, struct device *devs, int max);

/**
 * @brief Lưu mọi thiết bị xuống file cấu hình, an toàn khi mất điện: ghi ra
 *        file tạm `config.tmp` rồi `rename` đè lên file thật (thao tác nguyên tử).
 * @return 0 nếu thành công
 */
int  dev_save(const char *path, struct device *devs, int n);

/**
 * @brief Tạo chuỗi thông tin trạng thái gửi cho client (trong phản hồi
 *        CONNECT/INFO), vd `FAN power=ON mode=AUTO running=0 tmax=30.0 tp1=26.0`.
 *        Thiết bị đang tắt nguồn thì giá trị đo được hiện là NA.
 * @param out   bộ đệm đích
 * @param outsz kích thước `out`
 */
void dev_info(const struct device *d, char *out, size_t outsz);

/**
 * @brief Kiểm tra và áp MỘT cặp `k=v` lên thiết bị (vd `tmax=35`, `schedule=06:00,17:00`).
 *
 * Kiểm tra khoảng giá trị và ràng buộc giữa các ngưỡng (tp1 < tmax, tmin < tp2,
 * hmin < hp). Chỉ gọi trên BẢN SAO nếu cần "hoặc tất cả hoặc không".
 *
 * @return 0 nếu OK; 405 nếu khóa không hỗ trợ cho loại này; 406 nếu giá trị sai
 */
int  dev_set(struct device *d, char *kv);

/**
 * @brief Thêm một thiết bị MỚI loại `t` vào cuối mảng, với id ngẫu nhiên
 *        không trùng thiết bị nào đang có, mật khẩu 123456 và thông số mặc định.
 * @param n  [vào/ra] số thiết bị hiện có, tăng thêm 1 nếu thành công
 * @param max sức chứa của mảng `devs`
 * @return chỉ số của thiết bị mới, hoặc -1 nếu loại không hợp lệ / mảng đã đầy
 */
int  dev_add(struct device *devs, int *n, int max, enum dtype t);

/**
 * @brief Xóa thiết bị có id `id` khỏi mảng (các thiết bị sau dồn lên).
 * @param n [vào/ra] số thiết bị hiện có, giảm đi 1 nếu xóa được
 * @return 0 nếu đã xóa, -1 nếu không có thiết bị đó
 */
int  dev_remove(struct device *devs, int *n, const char *id);

/** Hủy MỌI token của thiết bị (gọi sau khi đổi mật khẩu). */
void dev_drop_other_tokens(struct device *d);

#endif
