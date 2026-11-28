// Người Bạn Đồng Hành - Child Agent (Windows 10/11)
// Công khai (biểu tượng khay), không chụp màn hình, không keylogger, không MITM HTTPS, không lưu URL.
#include "common.hpp"
#include "net_client.hpp"
#include "policy.hpp"
#include "process_monitor.hpp"
#include "time_tracker.hpp"
#include "ui.hpp"
#include "web_blocker.hpp"

#include <shellapi.h>

using namespace nbdh;

namespace {

PolicyStore g_policy;
Mutex g_lastMutex;
std::string g_lastBlockedExe, g_lastBlockedSha;

std::string readFile(const std::wstring& path) {
  std::string out;
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return out;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
  fclose(f);
  return out;
}
void writeFile(const std::wstring& path, const std::string& data) {
  FILE* f = _wfopen(path.c_str(), L"wb");
  if (!f) return;
  fwrite(data.data(), 1, data.size(), f);
  fclose(f);
}

bool quotaExhausted(const Policy& p, TimeTracker& tr) {
  long long total = p.todaySec + tr.pendingTotalSec();
  long long leisure = p.leisureSec + tr.pendingLeisureSec(p);
  bool dailyOut = p.dailyLimitMin > 0 && total >= (long long)(p.dailyLimitMin + p.bonusMin) * 60;
  bool leisureOut = p.leisureLimitMin > 0 && leisure >= (long long)(p.leisureLimitMin + p.bonusMin) * 60;
  return dailyOut || leisureOut;
}

std::string statusText(TimeTracker& tr) {
  Policy p = g_policy.get();
  if (!p.valid) return "Chưa kết nối được máy chủ của bố mẹ.";
  long long total = (p.todaySec + tr.pendingTotalSec()) / 60;
  long long leisure = (p.leisureSec + tr.pendingLeisureSec(p)) / 60;
  std::string s = "Hôm nay bạn đã dùng máy: " + std::to_string(total) + " phút";
  s += p.dailyLimitMin ? " / " + std::to_string(p.dailyLimitMin + p.bonusMin) + " phút\n" : " (không giới hạn)\n";
  s += "Giải trí + game: " + std::to_string(leisure) + " phút";
  s += p.leisureLimitMin ? " / " + std::to_string(p.leisureLimitMin + p.bonusMin) + " phút" : " (không giới hạn)";
  if (p.bonusMin) s += "\nThời gian thưởng hôm nay: +" + std::to_string(p.bonusMin) + " phút";
  return s;
}

bool firstRunConsent() {
  std::wstring marker = exeDir() + L"consent.ok";
  if (GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
  int r = askYesNo(L"Người Bạn Đồng Hành - Thông báo minh bạch",
                   L"Chương trình này giúp gia đình quản lý thời gian dùng máy và sẽ chạy CÔNG KHAI (biểu tượng 🤝 ở khay hệ thống).\n\n"
                   L"• Có ghi nhận: tổng thời gian dùng máy theo nhóm (Học tập / Giải trí / Game).\n"
                   L"• KHÔNG chụp màn hình, KHÔNG ghi phím, KHÔNG xem nội dung web/HTTPS, KHÔNG lưu lịch sử trang web.\n"
                   L"• Dữ liệu tự xóa sau 90 ngày. Bạn xem được báo cáo và gửi yêu cầu cho bố mẹ bất cứ lúc nào.\n\n"
                   L"Bạn và bố mẹ đã trao đổi và đồng ý tiếp tục?");
  if (r != IDYES) return false;
  writeFile(marker, "consent\n");
  return true;
}

// Chế độ một lần: ChildAgent.exe --request time 30 "lý do"   |   ChildAgent.exe --request app game.exe "lý do"
int oneShotRequest(NetClient& net, int argc, wchar_t** argv) {
  if (argc < 5) { showMessage(L"Người Bạn Đồng Hành", L"Cú pháp: ChildAgent.exe --request time <phút> \"lý do\"\n   hoặc: ChildAgent.exe --request app <tên.exe> \"lý do\""); return 2; }
  std::string type = toUtf8(argv[2]), what = toUtf8(argv[3]), reason = toUtf8(argv[4]), err;
  bool ok = (type == "time") ? net.sendRequest("time", "", "", atoi(what.c_str()), reason, err)
                             : net.sendRequest("app", lower(what), "", 0, reason, err);
  showMessage(L"Người Bạn Đồng Hành", ok ? L"Đã gửi yêu cầu cho bố mẹ." : toWide("Gửi thất bại: " + err), ok ? MB_OK | MB_ICONINFORMATION : MB_OK | MB_ICONWARNING);
  return ok ? 0 : 1;
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
  int argc = 0;
  wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  AgentConfig cfg = loadConfig();
  NetClient net(cfg);

  if (argc >= 2 && std::wstring(argv[1]) == L"--request") return oneShotRequest(net, argc, argv);

  HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\NguoiBanDongHanhChildAgent");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    showMessage(L"Người Bạn Đồng Hành", L"Chương trình đang chạy. Hãy tìm biểu tượng 🤝 ở khay hệ thống (góc phải dưới).");
    return 0;
  }
  if (!firstRunConsent()) return 0;

  logLine("=== ChildAgent khởi động. Server: " + cfg.serverUrl);
  // Dùng lại chính sách đã lưu nếu chưa kết nối được server (chạy offline vẫn áp dụng luật cũ).
  std::wstring cachePath = exeDir() + L"policy.cache.json";
  {
    Policy cached;
    if (parsePolicy(readFile(cachePath), cached)) { cached.todaySec = cached.leisureSec = 0; g_policy.set(std::move(cached)); }
  }

  TimeTracker tracker;
  ProcessMonitor monitor;
  ProcessBlocker blocker(monitor);
  WebBlocker web;
  TrayUi ui;

  UiCallbacks cb;
  cb.lastBlockedApp = [] { Guard g(g_lastMutex); return g_lastBlockedExe; };
  cb.reportUrl = [&cfg] { return cfg.serverUrl + "/report.html?key=" + cfg.apiKey; };
  cb.statusText = [&tracker] { return statusText(tracker); };
  cb.submitRequest = [&net, &ui](bool isApp, const std::string& app, int minutes, const std::string& reason) {
    std::string sha;
    if (isApp) { Guard g(g_lastMutex); if (lower(app) == g_lastBlockedExe) sha = g_lastBlockedSha; }
    startThread([&net, &ui, isApp, app, minutes, reason, sha] {
      std::string err;
      bool ok = isApp ? net.sendRequest("app", lower(app), sha, 0, reason, err) : net.sendRequest("time", "", "", minutes, reason, err);
      ui.balloon("Người Bạn Đồng Hành", ok ? "Đã gửi yêu cầu cho bố mẹ. Chờ bố mẹ duyệt nhé!" : "Gửi thất bại: " + err);
      logLine(std::string("Yêu cầu ") + (isApp ? "mở ứng dụng " + app : "thêm " + std::to_string(minutes) + " phút") + (ok ? " - đã gửi" : " - lỗi: " + err));
    });
  };
  if (!ui.create(cb)) { showMessage(L"Người Bạn Đồng Hành", L"Không tạo được biểu tượng khay hệ thống.", MB_OK | MB_ICONERROR); return 1; }
  ui.balloon("Người Bạn Đồng Hành đang chạy", "Mình chạy công khai: chỉ đếm thời gian dùng máy, không chụp màn hình hay ghi phím.");

  web.startServer();

  // Luồng mạng: kéo chính sách mỗi 3 giây, gửi báo cáo tổng hợp mỗi 30 giây, báo kết quả duyệt yêu cầu.
  HANDLE netThread = startThread([&] {
    std::set<int> seen;
    bool first = true;
    int tick = 0;
    while (!g_stop) {
      std::string raw;
      Policy p;
      if (net.fetchPolicy(raw) && parsePolicy(raw, p)) {
        if (first) for (auto& d : p.decisions) seen.insert(d.id);
        for (auto& d : p.decisions) {
          if (seen.insert(d.id).second) {
            bool ok = d.status == "approved";
            std::string what = d.type == "time" ? "thêm " + std::to_string(d.minutes) + " phút" : "mở " + d.appName;
            ui.balloon(ok ? "Bố mẹ đã DUYỆT ✔" : "Bố mẹ chưa đồng ý", std::string("Yêu cầu ") + what + (ok ? " đã được chấp nhận." : " chưa được chấp nhận. Hãy nói chuyện với bố mẹ nhé."));
          }
        }
        first = false;
        g_policy.set(p);
        writeFile(cachePath, raw);
      }
      if (++tick % 10 == 0) {  // ~30 giây
        Policy cur = g_policy.get();
        std::vector<UsageItem> items;
        tracker.takePending(items, cur);
        if (!items.empty() && !net.sendUsage(items)) tracker.restore(items);
      }
      sleepInterruptible(3000);
    }
  });

  // Luồng thực thi: mỗi giây đếm thời gian; mỗi 2 giây quét/chặn tiến trình; áp dụng chặn web khi có thay đổi.
  HANDLE workThread = startThread([&] {
    int tick = 0;
    std::string lastWebKey;
    ULONGLONG lastWebApply = 0;
    while (!g_stop) {
      Policy p = g_policy.get();
      tracker.tick(p);
      if (p.valid) {
        if (tick % 2 == 0)
          blocker.enforce(p, quotaExhausted(p, tracker), [&](const std::string& exe, const std::string& reason, const std::string& sha) {
            static ULONGLONG lastNotify = 0;
            { Guard g(g_lastMutex); g_lastBlockedExe = exe; g_lastBlockedSha = sha; }
            ULONGLONG now = GetTickCount64();
            if (now - lastNotify > 5000) {
              lastNotify = now;
              ui.balloon("Ứng dụng đã bị đóng: " + exe, "Lý do: " + reason + ". Cần dùng? Bấm biểu tượng 🤝 → Xin mở ứng dụng.");
            }
          });
        std::string key = std::string(p.safeSearch ? "S|" : "N|");
        for (auto& d : p.blockedDomains) key += d + ",";
        ULONGLONG now = GetTickCount64();
        if (key != lastWebKey || now - lastWebApply > 30000) {  // định kỳ ghi lại để chống bị sửa hosts
          if (web.apply(p.blockedDomains, p.safeSearch)) lastWebKey = key;
          lastWebApply = now;
        }
      }
      if (tick % 30 == 0) ui.setTip(statusText(tracker).substr(0, 120));
      tick++;
      sleepInterruptible(1000);
    }
  });

  ui.run();  // vòng lặp thông điệp của biểu tượng khay - chạy đến khi trẻ chọn Thoát

  g_stop = true;
  if (netThread) { WaitForSingleObject(netThread, 8000); CloseHandle(netThread); }
  if (workThread) { WaitForSingleObject(workThread, 8000); CloseHandle(workThread); }
  {  // gửi nốt số liệu còn lại
    std::vector<UsageItem> items;
    tracker.takePending(items, g_policy.get());
    net.sendUsage(items);
  }
  web.stopServer();
  web.clear();
  logLine("=== ChildAgent đã thoát.");
  if (single) CloseHandle(single);
  WSACleanup();
  return 0;
}
