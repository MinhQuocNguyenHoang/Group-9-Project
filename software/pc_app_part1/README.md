# Ứng dụng PC viết bằng C (GUI Desktop + SQLite + Cloud F4)

Thư mục này được tách riêng **bên ngoài** dự án Simplicity Studio (`Do_an_cuoi_ky`) để tránh xung đột build với firmware EFR32xG21.

## 1. Đáp ứng tiêu chí Phiếu đánh giá 2026
- **Mục C — UART & Ứng dụng PC viết bằng C (1,5/1,5đ)**:
  - 100% viết bằng ngôn ngữ C (Win32 API + GDI Double-Buffered + Windows Visual Styles v6).
  - Giao tiếp 2 chiều đa luồng, đóng khung `$<BODY>*<XX>\r\n` kèm XOR checksum 8-bit, lọc khung lỗi, phát hiện rút cáp USB / timeout & tự kết nối lại, đồng bộ cấu hình `GET:CFG` + retry 3 lần.
- **Mục F — Cơ sở dữ liệu & Truy vấn (Mức F4 — 1,5/1,5đ Online nâng cao)**:
  - **SQLite3 cục bộ** (`env_data.db`, nhúng tĩnh `libsqlite3.a`, không cần cài server): 2 bảng chuẩn hóa (`sensor_readings` + `system_events`), kiểm tra dải vật lý loại bỏ bản ghi lỗi, chống trùng bằng `UNIQUE record_uid`.
  - **Đồng bộ Cloud Online qua HTTPS REST API (WinHTTP)**: kết nối trực tiếp Supabase PostgreSQL (hoặc REST API tương thích), xác thực qua `apikey` + `Authorization: Bearer`, bộ đệm offline SQLite tự động **retry đẩy bù khi mất mạng → có mạng lại** (không trùng bản ghi nhờ `on_conflict=record_uid`).
  - **Cửa sổ Quản lý CSDL & Cloud (`CSDL & Cloud (F4)`)**: truy vấn & lọc theo **khoảng thời gian / cảm biến / cảnh báo / bản ghi chờ sync** từ cả **Local SQLite** lẫn **Cloud Online**, tính thống kê **Min / TB / Max**, và nút **Kiểm tra nhất quán (Local vs Cloud)**.
- **Mục G — Độ tin cậy & Demo (1,0/1,0đ)**:
  - Ghi log đối chứng `sensor_log.csv` + `events.log`, nút demo gửi thử khung sai checksum, kiểm thử rút cáp & rớt mạng phục hồi có minh chứng.

## 2. Hướng dẫn thiết lập Cloud Supabase (chỉ mất 2 phút để chạy F4)
1. Đăng ký/đăng nhập miễn phí tại [https://supabase.com](https://supabase.com) và tạo 1 Project mới.
2. Mở mục **SQL Editor** trên Supabase → copy toàn bộ nội dung file `supabase_schema.sql` trong thư mục này → nhấn **Run**.
3. Vào **Project Settings → API** → copy **Project URL** (dạng `https://xxxx.supabase.co`) và **anon public API Key**.
4. Mở `pc_app.exe` → nhấn nút xanh **CSDL & Cloud (F4)** trên thanh tiêu đề → dán `Cloud URL`, `API Key`, tick **Bật Auto-Sync & Retry khi mất mạng** → nhấn **Lưu cấu hình** → nhấn **Test xác thực**.

## 3. Biên dịch & Chạy (Windows + MinGW GCC)
```bat
build.bat
```
Tạo ra 2 file chạy độc lập (không cần cài thêm DLL):
- `pc_app.exe` — Ứng dụng GUI Desktop chính (nhấp đúp để mở).
- `pc_app_cli.exe` — Bản console dòng lệnh & tự kiểm thử `pc_app_cli.exe --selftest` (7/7 test giao thức + SQLite).
