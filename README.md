<div align="center">

# 🐔 Chickegg_LTM

**Hệ thống mô phỏng chăm sóc gà lấy trứng qua mạng**

Bài tập lớn môn Thực hành lập trình mạng (IT4062), ĐH Bách khoa Hà Nội

![C11](https://img.shields.io/badge/C-C11-blue)
![POSIX](https://img.shields.io/badge/POSIX-poll%20%7C%20sockets-green)
![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20macOS-lightgrey)
![Threads](https://img.shields.io/badge/threads-single-orange)

</div>

Hai chương trình C nói chuyện với nhau chỉ qua socket: `farm_sim` đóng vai **toàn bộ thiết bị trong chuồng** (và là server), `controller` là **ứng dụng của người chăn nuôi**.

<p align="center">
  <img src="assets/overview.png" alt="Màn hình Tổng quan chuồng" width="70%">
</p>

## Mục lục
- [Tính năng](#tính-năng)
- [Kiến trúc](#kiến-trúc)
- [Bắt đầu nhanh](#bắt-đầu-nhanh)
- [Demo từng bước](#demo-từng-bước)
- [Giao thức](#giao-thức)
- [Thiết bị và luật tự động](#thiết-bị-và-luật-tự-động)
- [Log dễ đọc](#log-dễ-đọc)
- [Điểm nổi bật trong mã nguồn](#điểm-nổi-bật-trong-mã-nguồn)
- [Cấu trúc thư mục](#cấu-trúc-thư-mục)

## Tính năng

| | |
|---|---|
| 🔎 **Quét thiết bị** | UDP broadcast cổng 5555, tự cập nhật địa chỉ khi thiết bị đổi mạng |
| 🔐 **Xác thực** | mật khẩu từng thiết bị → token 128 bit từ `/dev/urandom` (giữ trong RAM) |
| 🎛️ **Điều khiển** | bật/tắt nguồn, đặt ngưỡng và lịch, chạy tay hoặc trả về tự động |
| 🌡️ **Tự động hóa** | quạt, đèn sưởi, phun sương theo hai ngưỡng (có vùng trễ); cho ăn, uống theo lịch |
| 📊 **Tổng quan chuồng** | một màn gộp nhiệt độ, độ ẩm, trứng và trạng thái mọi thiết bị |
| ➕ **Thêm/gỡ lúc chạy** | gõ `add FAN` hoặc `remove <id>` trên server, quét lại là thấy |
| 📝 **Log** | mỗi thiết bị một file, canh cột, ghi rõ ai gọi lệnh gì và kết quả |
| ⚡ **Hiệu năng** | một luồng dùng `poll`, tối đa 64 kết nối, đo được ~26.000 lệnh/giây |

## Kiến trúc

```mermaid
flowchart LR
    U([👤 Người dùng]) --> C[controller<br/>client/]
    C -- "UDP 5555<br/>SCAN (broadcast)" --> S
    C -- "TCP<br/>CONNECT / INFO / SET ..." --> S
    S[farm_sim<br/>sim/] --> D1[SENSOR]
    S --> D2[EGG]
    S --> D3[FEEDER / DRINKER]
    S --> D4[FAN / HEATER / MIST]
    S -. ghi .-> L[(logs/ID.log<br/>config.txt)]
    C -. ghi .-> F[(data/farm.db<br/>data/app_id)]
```

- Hai tiến trình **không đọc file của nhau**, chỉ có hai kênh: UDP để quét, TCP để gửi lệnh.
- `common/` chứa phần dùng chung: bộ đệm ghép dòng TCP, hàm gửi trọn gói, hằng số giao thức.
- Mỗi lệnh dùng một kết nối TCP, không giữ phiên.

## Bắt đầu nhanh

Yêu cầu: `gcc` (hoặc `clang`), `make`, môi trường POSIX (Linux, macOS).

```bash
make                          # build farm_sim và controller (-Wall -Wextra, không cảnh báo)

# Terminal 1: server mô phỏng
./farm_sim config.txt 6000    # <file cấu hình> <cổng TCP>

# Terminal 2: ứng dụng người dùng
./controller data 127.0.0.1   # <thư mục dữ liệu> <địa chỉ để quét>
```

Nếu `config.txt` chưa có hoặc rỗng, server tự tạo **14 thiết bị mặc định** (2 thiết bị mỗi loại, mật khẩu `123456`).

**Lệnh gõ trên server (stdin của `farm_sim`):**

| Lệnh | Tác dụng |
|---|---|
| `temp 32` / `hum 40` | đặt nhiệt độ, độ ẩm hiện tại để thử luật tự động |
| `egg 10` | thêm trứng vào bộ đếm |
| `add FAN` | thêm một thiết bị mới (id ngẫu nhiên, mật khẩu `123456`) |
| `remove <id>` | gỡ thiết bị |
| `list` | liệt kê thiết bị |

## Demo từng bước

**1. Menu chính của controller**

<p align="center"><img src="assets/controller-menu.png" alt="Menu chính" width="55%"></p>

**2. Quy trình mẫu**

1. Mục **1** tạo chuồng (ví dụ "Chuong A", "Chuong B").
2. Mục **2** quét, chọn thiết bị chưa có để thêm vào chuồng (chọn thiết bị đã thêm sẽ gỡ nó).
3. Mục **3** chọn thiết bị → **kết nối** (sai mật khẩu → `401`, đúng → nhận token) → đặt ngưỡng, bật/tắt, đổi mật khẩu.
4. Ở server gõ `temp 32`, vài giây sau quạt **tự bật** và log ghi lý do.
5. Mục **4** xem tổng quan cả chuồng (ảnh ở đầu trang).

**3. Log của thiết bị** (`logs/<id>.log`)

<p align="center"><img src="assets/log.png" alt="Log thiết bị" width="85%"></p>

## Giao thức

Văn bản, mỗi lệnh một dòng kết thúc bằng `\n` (chấp nhận cả `\r\n`), dòng tối đa 512 byte. Có thể thử bằng `nc`.

**Quét (UDP 5555):** gửi `SCAN <app_id>`, mỗi thiết bị trả `DEVICE <id> <loại> <cổng TCP>`.

**Điều khiển (TCP):**

| Lệnh | Tác dụng | Mã thành công |
|---|---|---|
| `CONNECT <id> <app_id> <mật khẩu>` | xác thực, nhận token | `100 <token> <info>` |
| `PASSWD <id> <token> <cũ> <mới>` | đổi mật khẩu, hủy mọi token | `110` |
| `INFO <id> <token>` | xem trạng thái, thông số | `120 ...` |
| `POWER <id> <token> ON\|OFF` | bật/tắt nguồn | `130` |
| `SET <id> <token> k=v ...` | đặt ngưỡng, lịch (nguyên tử) | `140` |
| `MODE <id> <token> AUTO` | trả về chế độ tự động | `150` |
| `ACT <id> <token> START\|STOP\|NOW [n]` | điều khiển trực tiếp | `160` |

**Mã lỗi:** `400` sai cú pháp · `401` sai mật khẩu · `402` token không hợp lệ · `404` không có thiết bị · `405` lệnh không hỗ trợ loại này · `406` giá trị không hợp lệ · `407` thiết bị đang tắt · `413` dòng quá dài.

Ví dụ thử bằng `nc`:

```text
$ nc 127.0.0.1 6000
CONNECT 979615e9 fc4ced08 abcd
100 <token 32 ký tự hex> <thông tin thiết bị>
INFO 979615e9 <token>
120 <thông tin thiết bị>
```

> `CONNECT` cần **id thiết bị** (8 ký tự hex, lấy từ kết quả quét hoặc `config.txt`), không phải tên loại. Lệnh `SCAN` chỉ chạy qua UDP.

## Thiết bị và luật tự động

| Loại | Chức năng | Luật |
|---|---|---|
| `SENSOR` | đo nhiệt độ T, độ ẩm H | cập nhật mỗi giây |
| `EGG` | đếm trứng | tăng dần theo thời gian |
| `FEEDER` / `DRINKER` | cho ăn, uống | chạy theo mốc `HH:MM`, mỗi mốc một lần/ngày |
| `FAN` | quạt | bật khi **T > tmax**, tắt khi **T ≤ tp1** |
| `HEATER` | đèn sưởi | bật khi **T < tmin**, tắt khi **T ≥ tp2** |
| `MIST` | phun sương | bật khi **H < hmin**, tắt khi **H ≥ hp** |

Hai ngưỡng khác nhau tạo **vùng trễ (hysteresis)** để thiết bị không bật tắt liên tục quanh một giá trị. `ACT START/STOP` chuyển sang chế độ tay, `MODE AUTO` trả về tự động. Lệnh `SET` **nguyên tử**: áp lên một bản sao, chỉ khi mọi giá trị hợp lệ mới ghi đè.

`config.txt`, mỗi thiết bị một dòng:

```text
979615e9 FAN abcd ON AUTO tmax=35.0 tp1=30.0
dabed7aa FEEDER 123456 ON AUTO w=1.000 schedule=06:00,17:00
```

## Log dễ đọc

Mỗi thiết bị ghi `logs/<id>.log`, cùng nội dung được in ra màn hình server (trừ `INFO`):

```text
2026-12-20 10:21:53  app=app00001  SET         140  cai dat thong so OK | tmax=35 tp1=32
2026-12-20 10:21:53  app=?         INFO        402  token khong hop le
2026-12-20 10:21:53  app=auto      AUTO-START    -  tu dong theo luat | temp=40.0 > tmax=35.0
```

`app=?` là token sai, `app=auto` là hệ thống tự chạy. Xem gộp theo thời gian:

```bash
./scripts/show_logs.sh              # toàn bộ
./scripts/show_logs.sh FAN --tail 5 # chỉ quạt, 5 dòng cuối
```

## Điểm nổi bật trong mã nguồn

**Vòng lặp `poll` một luồng** ([sim/main.c](sim/main.c)): timeout tính tới nhịp 1 giây kế tiếp, nên vừa chờ client vừa chạy đúng nhịp mô phỏng. Không cần khóa, không có race condition.

<p align="center"><img src="assets/code-poll.png" alt="poll loop" width="65%"></p>

**Bảng lệnh** ([sim/handler.c](sim/handler.c)): mỗi lệnh một hàm `cmd_*`, thêm lệnh mới chỉ cần thêm một dòng. Sáu lệnh cần token đều đi qua `auth_device`.

<p align="center"><img src="assets/code-dispatch.png" alt="dispatch table" width="60%"></p>

**`connect()` có timeout 2 giây** ([client/remote.c](client/remote.c)): non-blocking, chờ `poll(POLLOUT)`, đọc `SO_ERROR`; địa chỉ cũ không làm chương trình đứng.

<p align="center"><img src="assets/code-timeout.png" alt="connect timeout" width="75%"></p>

Một số quyết định thiết kế:
- TCP là luồng byte: mỗi kết nối có bộ đệm dòng (`linebuf` 4096 byte), xử lý được gói bị tách và nhiều lệnh dính nhau.
- Socket client đặt `O_NONBLOCK`, một client chậm không làm treo server.
- Token chỉ ở RAM, đổi mật khẩu hủy toàn bộ token.
- `config.txt` được ghi qua file tạm rồi `rename`, tránh hỏng file khi mất điện.

**Hạn chế đã biết:** mật khẩu và token đi dạng chữ thường (chưa có TLS), chưa giới hạn số lần thử mật khẩu, hàm gửi chưa có bộ đệm riêng với `POLLOUT`.

## Cấu trúc thư mục

```text
.
├── sim/            farm_sim: vòng lặp poll, thiết bị, xử lý lệnh, luật tự động
├── client/         controller: menu, lưu chuồng (store), gọi từ xa (remote)
├── common/         ghép dòng TCP, gửi trọn gói, hằng số giao thức
├── scripts/        show_logs.sh: xem log gộp theo thời gian
├── assets/         ảnh minh họa trong README
├── config.txt      cấu hình thiết bị mẫu
└── Makefile
```

Sinh ra khi chạy hoặc build (`logs/`, `data/`, `*.o`, binary `farm_sim` và `controller`) đã nằm trong `.gitignore`.
