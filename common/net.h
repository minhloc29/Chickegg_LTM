#ifndef NET_H
#define NET_H

/**
 * @file common/net.h
 * @brief Tiện ích mạng dùng chung: ghép byte TCP thành dòng, gửi trọn gói,
 *        sinh chuỗi hex ngẫu nhiên.
 */
#include <stddef.h>

/**
 * @brief "Túi" gom byte nhận từ TCP rồi cắt thành từng dòng hoàn chỉnh.
 *
 * TCP là luồng byte: một lần recv() có thể nhận nửa dòng, hoặc 2 dòng dính
 * nhau. Ta nhét mọi thứ vào túi (lb_feed) rồi rút từng dòng đủ "\n" (lb_getline).
 */
struct linebuf {
    char data[4096];   /**< vùng chứa byte */
    size_t n;          /**< số byte đang lưu */
    size_t pos;        /**< đã rút tới vị trí nào */
};

/** Làm rỗng túi. */
void lb_init(struct linebuf *lb);

/**
 * @brief Bỏ thêm `n` byte mới nhận vào túi (tự dọn phần đã rút để dùng lại chỗ).
 * @return 0 nếu OK; khác 0 nếu túi đầy (client gửi quá nhiều mà chưa có dòng nào hoàn chỉnh)
 */
int  lb_feed(struct linebuf *lb, const char *data, size_t n);

/**
 * @brief Rút MỘT dòng hoàn chỉnh (đã bỏ "\r\n", kết thúc bằng '\0') ra `out`.
 * @param out   mảng đích
 * @param outsz kích thước tối đa của `out` (chống tràn)
 * @return 1 nếu lấy được 1 dòng; 0 nếu chưa đủ một dòng; -1 nếu dòng dài hơn `outsz`
 */
int  lb_getline(struct linebuf *lb, char *out, size_t outsz);

/**
 * @brief Gửi hết chuỗi `s` qua socket (lặp send() tới khi gửi xong, không gây SIGPIPE).
 * @return số byte đã gửi, hoặc -1 nếu lỗi / đối phương đóng / socket non-blocking đầy
 */
int  send_all(int fd, const char *s);

/**
 * @brief Sinh `nbytes` byte ngẫu nhiên (từ /dev/urandom) và ghi dạng hex
 *        (2 ký tự/byte) vào `out`, kết thúc bằng '\0'. `out` cần >= 2*nbytes+1 byte.
 *        Dùng để tạo token, id thiết bị, app id.
 */
void random_hex(char *out, int nbytes);

#endif
