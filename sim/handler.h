#ifndef SIM_HANDLER_H
#define SIM_HANDLER_H

#include "sim/device.h"

/**
 * @brief Trạng thái chung của server, truyền cho mọi hàm xử lý.
 */
struct sim_state {
    struct device *devs;   /**< mảng các thiết bị đang mô phỏng */
    int ndev;              /**< số thiết bị trong `devs` */
    const char *logdir;    /**< thư mục chứa log từng thiết bị (logs/<id>.log) */
    int dirty;             /**< =1 khi có thay đổi cần lưu xuống config.txt */
    int echo;              /**< =1: in mỗi sự kiện (trừ INFO) ra stderr cho người xem demo */
};

/**
 * @brief Xử lý MỘT dòng lệnh từ client và gửi lại MỘT dòng phản hồi.
 *
 * Các lệnh: CONNECT, PASSWD, INFO, POWER, SET, MODE, ACT. Động từ lạ hoặc
 * thiếu tham số thì trả `400 syntax`.
 *
 * Ví dụ:
 * @code
 *   handle_line(&st, fd, "POWER 84b4ba4b <token> OFF");   // gửi "130 OK\r\n"
 * @endcode
 *
 * @param st  trạng thái server; được đặt `st->dirty = 1` nếu có thiết lập
 *            cần lưu lại (mật khẩu, nguồn, thông số, chế độ)
 * @param fd  socket của client để gửi phản hồi
 * @param cmd dòng lệnh, đã bỏ "\r\n" ở cuối
 */
void handle_line(struct sim_state *st, int fd, char *cmd);

/**
 * @brief "Nhịp 1 giây" của mô phỏng: áp các luật tự động.
 *
 *  - FAN/HEATER/MIST ở chế độ AUTO tự bật/tắt theo nhiệt độ/độ ẩm (có trễ).
 *  - FEEDER/DRINKER tới giờ hẹn thì tự cho ăn/uống (mỗi mốc 1 lần/ngày).
 *  - EGG thỉnh thoảng tăng 1 trứng.
 *
 * Gọi đúng 1 lần mỗi giây từ vòng lặp chính, sau khi môi trường đã cập nhật.
 *
 * @param st     trạng thái server
 * @param temp   nhiệt độ môi trường hiện tại (đọc, không sửa)
 * @param hum    độ ẩm môi trường hiện tại (đọc, không sửa)
 * @param simday số thứ tự ngày mô phỏng, dùng để mỗi mốc hẹn giờ chỉ chạy 1 lần/ngày
 */


 
void sim_tick(struct sim_state *st, double *temp, double *hum, int simday);

#endif
