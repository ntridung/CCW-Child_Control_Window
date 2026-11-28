# 🤝 Người Bạn Đồng Hành — Kiểm soát máy tính trẻ em theo nguyên tắc Minh bạch & Tôn trọng quyền riêng tư

Đồ án môn Mạng máy tính & Bảo mật. Ba thành phần giao tiếp qua LAN/HTTP:

```
┌────────────────────┐  GET /api/policy (3s)   ┌───────────────────────┐   HTTP    ┌──────────────────┐
│ Child Agent (C++20)│ ───────────────────────►│ Sync Server           │◄─────────►│ Parent Web       │
│ Windows 10/11      │  POST /api/usage (30s)  │ FastAPI + SQLite      │  (poll 3s)│ HTML+Tailwind+JS │
│ tray + Win32 API   │  POST /api/request      │ server_backend/       │           │ parent_web/      │
└────────────────────┘ ───────────────────────►└───────────────────────┘           └──────────────────┘
```

```
nguoi-ban-dong-hanh/
├── README.md
├── agent_windows/          # Child Agent (C++20, CMake, chỉ Win32 API)
│   ├── CMakeLists.txt  mingw-w64.cmake  build_mingw.sh  agent.ini.example
│   └── src/  main.cpp  common.hpp  json.hpp  policy.hpp
│             net_client.*  process_monitor.* (ProcessMonitor + ProcessBlocker)
│             web_blocker.*  time_tracker.*  ui.*
├── server_backend/         # server.py (FastAPI + SQLite), requirements.txt, run_server.sh
└── parent_web/             # index.html, app.js, report.html (báo cáo dùng chung cho cả trẻ)
```

## 1. Nguyên tắc Privacy & Consent (được thực thi trong code)

| Cam kết | Cách thực hiện |
|---|---|
| Không chụp màn hình / keylogger | Không có API chụp ảnh hay hook bàn phím. `GetLastInputInfo` chỉ cho biết *có thao tác hay không*. |
| Không giải mã HTTPS, không lưu URL | Chặn web chỉ bằng file `hosts` (theo tên miền). Không proxy, không cài chứng chỉ. |
| Chỉ lưu tổng thời lượng theo nhóm | Bảng `app_usage(day, app, category, seconds)`; nhóm: Học tập / Giải trí / Game. Không đọc tiêu đề cửa sổ. |
| Xóa sau 90 ngày | `purge_old()` chạy lúc khởi động và tối đa 1 lần/giờ. |
| Chạy công khai | Biểu tượng khay hệ thống 🤝; hộp thoại đồng ý ở lần chạy đầu; menu "Điều gì đang được ghi nhận?"; ghi log `agent.log`. |

## 2. Cài đặt (Arch Linux)

```bash
sudo pacman -S --needed mingw-w64-gcc cmake python
bash setup_project.sh          # tạo thư mục nguoi-ban-dong-hanh/
cd nguoi-ban-dong-hanh
```

### Chạy Sync Server (1 lệnh)
```bash
export NBDH_PARENT_KEY='mat-khau-phu-huynh'   # đổi khỏi giá trị mặc định!
export NBDH_AGENT_KEY='khoa-may-tre'
bash server_backend/run_server.sh              # tạo venv, cài fastapi+uvicorn, chạy cổng 8080
```
Mở `http://<IP-máy-server>:8080/` trên máy tính/điện thoại, nhập khóa phụ huynh.
(Tùy chọn demo biểu đồ: `NBDH_DEMO=1` rồi `curl -X POST -H "X-Api-Key: <khóa phụ huynh>" http://localhost:8080/api/dev/seed`.)

### Biên dịch `ChildAgent.exe`
Cross-compile từ Linux (liên kết tĩnh `-static -static-libgcc -static-libstdc++`, chỉ phụ thuộc DLL hệ thống Windows):
```bash
bash agent_windows/build_mingw.sh
# tương đương:
cmake -S agent_windows -B agent_windows/build-mingw -DCMAKE_TOOLCHAIN_FILE=mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build agent_windows/build-mingw -j
```
Biên dịch trực tiếp trên Windows (MSYS2 MinGW64 hoặc Visual Studio):
```bat
cmake -S agent_windows -B build -G "MinGW Makefiles" && cmake --build build
:: hoặc với MSVC:  cmake -S agent_windows -B build && cmake --build build --config Release
```

### Triển khai trên máy trẻ
1. Chép `ChildAgent.exe` + `agent.ini` (sửa `server=http://<IP-server>:8080`, `key=<khóa máy trẻ>`) vào một thư mục, ví dụ `C:\NBDH\`.
2. **Chuột phải → Run as administrator** (cần để ghi `C:\Windows\System32\drivers\etc\hosts` và mở cổng 80).
3. Bấm "Có" ở hộp thoại minh bạch lần đầu. Biểu tượng 🤝 xuất hiện ở khay hệ thống.

## 3. Kịch bản demo 3 tính năng

### Demo 1 — Chống đổi tên `.exe` (chặn theo SHA-256)
1. Trên máy trẻ (PowerShell): `copy C:\Windows\System32\notepad.exe C:\Users\Public\bai_tap.exe`
   rồi `Get-FileHash C:\Users\Public\bai_tap.exe -Algorithm SHA256` → sao chép chuỗi hash.
2. Web phụ huynh → **Ứng dụng** → dán SHA-256, tick **Khóa hoàn toàn**, Lưu (appName để trống).
3. Chạy `bai_tap.exe` → bị đóng trong ≤ 2 giây, hiện thông báo "nhận diện bằng mã SHA-256 dù tệp đã đổi tên".
   Đổi tên tiếp thành `abc.exe` hoặc chép sang thư mục khác → vẫn bị chặn. (Muốn thử khung giờ: đặt `startHour/endHour` không chứa giờ hiện tại.
   Muốn thử chữ ký số: bỏ tick Khóa, tick **Yêu cầu chữ ký số hợp lệ** → file chưa ký bị chặn.)

### Demo 2 — Chặn web có trang giáo dục
1. Web phụ huynh → **Lọc Web** → bật **Game web** → Lưu (máy trẻ nhận trong ~3 giây, `hosts` được cập nhật và flush DNS).
2. Trên máy trẻ mở **`http://demo.nbdh.test`** (hoặc `http://friv.com`) → hiện trang cảnh báo mang tính giáo dục.
   `ping friv.com` → trả về `127.0.0.1`. Bật **SafeSearch** để ép Google/Bing/YouTube vào chế độ an toàn.
3. Tắt danh mục → khối `NGUOI_BAN_DONG_HANH` trong `hosts` được gỡ.

> Giới hạn có chủ đích: do **không MITM HTTPS**, với trang `https://` bị chặn trình duyệt chỉ báo "không thể kết nối" (cổng 443 không có dịch vụ) chứ không hiện trang giáo dục. Đây là đánh đổi để giữ nguyên tắc riêng tư.

### Demo 3 — Xin thêm giờ theo thời gian thực
1. Máy trẻ: chuột phải biểu tượng 🤝 → **Xin thêm thời gian…** → nhập 30 phút + lý do → **Gửi cho bố mẹ**.
   (Dòng lệnh thay thế: `ChildAgent.exe --request time 30 "Em cần làm bài tập"`)
2. Web phụ huynh (tab **Yêu cầu**, tự cập nhật mỗi 3 giây): xuất hiện thẻ kèm lý do, huy hiệu đỏ, tiêu đề tab nhấp nháy số.
3. Bấm **Duyệt** → quỹ thời gian hôm nay +30 phút; máy trẻ nhận thông báo "Bố mẹ đã DUYỆT ✔" trong ≤ 3 giây. **Từ chối** → thông báo tương ứng.
4. Với app bị chặn: menu **Xin mở ứng dụng…** (tự điền tên app vừa bị đóng) → **Duyệt** sẽ tự mở khóa luật tương ứng.
5. Để thấy quỹ giải trí cạn: đặt "Quỹ giải trí" = 1 phút ở tab **Cài đặt**, dùng một app thuộc nhóm Game/Giải trí (ví dụ `steam.exe`, `spotify.exe`) → app bị đóng khi hết quỹ; xin thêm giờ để dùng tiếp.

## 4. API tóm tắt (header `X-Api-Key`)
| Ai | Endpoint |
|---|---|
| Agent | `GET /api/policy`, `POST /api/usage`, `POST /api/request` |
| Phụ huynh | `/api/dashboard`, `/api/rules` (GET/POST/PUT/DELETE), `/api/webfilter`, `/api/settings`, `/api/requests`, `/api/requests/{id}/approve|deny` |
| Cả hai | `GET /api/reports?days=7` (top ứng dụng + % theo nhóm) — trẻ mở từ menu khay "Xem báo cáo" |

Luật ứng dụng: `appName`, `sha256`, `isBlocked`, `startHour`, `endHour` (được dùng trong [start, end), hỗ trợ qua nửa đêm), `requireValidSignature`, `category`.
Một luật khớp tiến trình nếu **SHA-256 trùng HOẶC tên trùng**. Hạn mức `0` = không giới hạn.

## 5. Hạn chế & gợi ý gia cố (nên nêu trong báo cáo đồ án)
- Giao tiếp là HTTP trong LAN, khóa API dạng bearer: dùng trong mạng gia đình tin cậy; muốn an toàn hơn đặt Server sau reverse proxy HTTPS (agent hỗ trợ URL `https://`).
- Agent tự bảo vệ yếu: nên cho trẻ dùng **tài khoản Windows chuẩn** (không phải admin) và chạy agent bằng tài khoản admin của phụ huynh (Task Scheduler "At log on"), khi đó trẻ không tắt/sửa được `hosts`.
- Trình duyệt được tính vào nhóm "Học tập" vì hệ thống không đọc URL; có thể đổi nhóm bằng luật ứng dụng (trường `category`).
- DNS-over-HTTPS trong trình duyệt có thể vượt qua chặn bằng `hosts`; hãy tắt DoH hoặc dùng chính sách trình duyệt.
- Chữ ký số: kiểm tra chữ ký nhúng + catalog hệ thống bằng `WinVerifyTrust` (không kiểm tra thu hồi để tránh gọi mạng).
