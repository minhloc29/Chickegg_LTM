#ifndef PROTO_H
#define PROTO_H

/**
 * @file common/proto.h
 * @brief Hằng số của giao thức, dùng chung cho farm_sim (server) và controller (client).
 *
 * Tóm tắt giao thức (mỗi dòng kết thúc bằng "\r\n"):
 *   UDP 5555 :  SCAN <app_id>            ->  DEVICE <id> <loại> <cổng TCP>
 *   TCP      :  <LỆNH> <tham số...>      ->  <mã 3 chữ số> <nội dung>
 *   Mã 1xx = thành công, 4xx = lỗi (400 cú pháp, 401 sai mật khẩu, 402 token sai,
 *   404 không có thiết bị, 405 không hỗ trợ, 406 giá trị sai, 407 đang tắt, 413 dòng quá dài).
 */

#define PROTO_MAX_LINE  512    /**< độ dài tối đa một dòng, tính cả CRLF */
#define SCAN_PORT       5555   /**< cổng UDP để dò tìm thiết bị */
#define SIM_TICK_MS     1000   /**< chu kỳ mô phỏng của server (ms) */

#define DEVICE_ID_HEX   8      /**< id thiết bị: 8 ký tự hex */
#define APP_ID_HEX      8      /**< id ứng dụng controller: 8 ký tự hex */
#define TOKEN_HEX       32     /**< token đăng nhập: 32 ký tự hex */
#define PASS_MIN        4      /**< mật khẩu tối thiểu (hiện server dùng số 4 trực tiếp) */
#define PASS_MAX        32     /**< mật khẩu tối đa */
#define MAX_TOKENS      16     /**< số token tối đa mỗi thiết bị giữ cùng lúc */
#define MAX_SCHED       8      /**< số mốc hẹn giờ tối đa của FEEDER/DRINKER */
#define MAX_DEV         128    /**< số thiết bị tối đa trong 1 server */
#define MAX_CONN        64     /**< số kết nối TCP đồng thời tối đa */

#endif
