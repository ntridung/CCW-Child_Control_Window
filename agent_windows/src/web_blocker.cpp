#include "web_blocker.hpp"

namespace nbdh {

static const char* kBegin = "# >>> NGUOI_BAN_DONG_HANH BEGIN (tự quản lý - đừng sửa)";
static const char* kEnd = "# <<< NGUOI_BAN_DONG_HANH END";

static std::wstring hostsPath() {
  wchar_t sys[MAX_PATH];
  UINT n = GetSystemDirectoryW(sys, MAX_PATH);
  return std::wstring(sys, n) + L"\\drivers\\etc\\hosts";
}

std::string WebBlocker::readHosts() {
  std::string out;
  HANDLE f = CreateFileW(hostsPath().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return out;
  char buf[8192];
  DWORD rd = 0;
  while (ReadFile(f, buf, sizeof buf, &rd, nullptr) && rd > 0) out.append(buf, rd);
  CloseHandle(f);
  return out;
}

bool WebBlocker::writeHosts(const std::string& content) {
  std::wstring p = hostsPath();
  SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
  HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD wr = 0;
  bool ok = WriteFile(f, content.data(), (DWORD)content.size(), &wr, nullptr) && wr == content.size();
  CloseHandle(f);
  return ok;
}

void WebBlocker::flushDns() {
  wchar_t cmd[] = L"ipconfig.exe /flushdns";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    WaitForSingleObject(pi.hProcess, 5000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }
}

std::string WebBlocker::resolveV4(const std::string& host) {
  ULONGLONG now = GetTickCount64();
  auto it = dnsCache_.find(host);
  if (it != dnsCache_.end() && now - it->second.second < 3600ULL * 1000) return it->second.first;
  std::string ip;
  addrinfo hints{}, *res = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &res) == 0 && res) {
    char buf[64] = {0};
    inet_ntop(AF_INET, &((sockaddr_in*)res->ai_addr)->sin_addr, buf, sizeof buf);
    ip = buf;
    freeaddrinfo(res);
  }
  if (!ip.empty()) dnsCache_[host] = {ip, now};
  return ip;
}

static bool validHost(const std::string& d) {
  if (d.empty() || d.size() > 100) return false;
  for (char c : d) if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  return true;
}

// Cắt khối do chúng ta quản lý ra khỏi nội dung hosts.
static std::string stripSection(const std::string& hosts) {
  size_t b = hosts.find(kBegin);
  if (b == std::string::npos) return hosts;
  size_t e = hosts.find(kEnd, b);
  size_t endPos = (e == std::string::npos) ? hosts.size() : hosts.find('\n', e);
  endPos = (endPos == std::string::npos) ? hosts.size() : endPos + 1;
  std::string out = hosts.substr(0, b) + hosts.substr(endPos);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out.empty() ? out : out + "\r\n";
}

bool WebBlocker::apply(const std::vector<std::string>& domains, bool safeSearch) {
  std::set<std::string> blocked;
  for (const auto& d : domains) {
    if (!validHost(d)) continue;
    blocked.insert(d);
    if (d.rfind("www.", 0) != 0) blocked.insert("www." + d);
    if (blocked.size() > 6000) break;
  }
  std::string section;
  for (const auto& d : blocked) section += "127.0.0.1 " + d + "\r\n::1 " + d + "\r\n";

  if (safeSearch) {  // ép SafeSearch bằng cách trỏ tên miền tìm kiếm tới máy chủ SafeSearch chính thức
    struct Map { const char* from; const char* to; };
    static const Map maps[] = {{"www.google.com", "forcesafesearch.google.com"}, {"google.com", "forcesafesearch.google.com"},
                               {"www.bing.com", "strict.bing.com"},
                               {"www.youtube.com", "restrict.youtube.com"}, {"m.youtube.com", "restrict.youtube.com"},
                               {"youtube.com", "restrict.youtube.com"}};
    for (const auto& m : maps) {
      if (blocked.count(m.from)) continue;
      std::string ip = resolveV4(m.to);
      if (!ip.empty()) section += ip + " " + m.from + "\r\n";
    }
  }

  std::string current = readHosts();
  std::string base = stripSection(current);
  std::string desired = base;
  if (!section.empty()) desired += std::string(kBegin) + "\r\n" + section + kEnd + "\r\n";
  if (desired == current) return true;  // không đổi -> không ghi, không flush DNS

  if (!writeHosts(desired)) {
    if (!warnedNoAdmin_) { warnedNoAdmin_ = true; logLine("Không ghi được file hosts - hãy chạy ChildAgent.exe bằng quyền Administrator."); }
    return false;
  }
  warnedNoAdmin_ = false;
  flushDns();
  logLine("Đã cập nhật hosts: " + std::to_string(blocked.size()) + " tên miền bị chặn, SafeSearch=" + (safeSearch ? "bật" : "tắt"));
  return true;
}

void WebBlocker::clear() {
  std::string current = readHosts();
  std::string base = stripSection(current);
  if (base != current && writeHosts(base)) { flushDns(); logLine("Đã gỡ khối chặn web khỏi hosts."); }
}

// ---- Mini HTTP server trả trang cảnh báo giáo dục -----------------------------------------
static std::string htmlEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      default: o += c;
    }
  }
  return o;
}

static std::string buildPage(const std::string& host) {
  std::string h = htmlEscape(host.empty() ? "trang web này" : host);
  std::string body =
      "<!DOCTYPE html><html lang=\"vi\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
      "<title>Trang này đang được bảo vệ</title><style>body{font-family:Segoe UI,Arial,sans-serif;background:#eef2ff;margin:0;color:#1e293b}"
      ".c{max-width:640px;margin:8vh auto;background:#fff;border-radius:16px;padding:32px;box-shadow:0 8px 30px rgba(0,0,0,.1)}"
      "h1{color:#4338ca;margin-top:0}li{margin:6px 0}.t{color:#64748b;font-size:14px}</style></head><body><div class=\"c\">"
      "<h1>🤝 Trang này đang được tạm chặn</h1>"
      "<p>Địa chỉ <b>" + h + "</b> thuộc nhóm trang mà gia đình mình đã thống nhất là chưa phù hợp.</p>"
      "<p><b>Vì sao lại chặn?</b></p><ul><li>Một số nội dung có thể không phù hợp với lứa tuổi hoặc dễ gây nghiện, tốn thời gian.</li>"
      "<li>Có những trang cố tình lừa lấy thông tin cá nhân hoặc tiền.</li></ul>"
      "<p><b>Bạn có thể làm gì?</b></p><ul><li>Nói chuyện với bố mẹ nếu bạn thấy trang này thật sự cần cho việc học.</li>"
      "<li>Nhấp biểu tượng 🤝 ở khay hệ thống để gửi yêu cầu kèm lý do.</li></ul>"
      "<p class=\"t\">Bố mẹ chỉ thấy tổng thời gian dùng máy theo nhóm. Không có ảnh chụp màn hình, không ghi phím và không lưu lịch sử trang web bạn đã xem.</p>"
      "</div></body></html>";
  return "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) +
         "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + body;
}

void WebBlocker::startServer() {
  if (serverThread_) return;
  serverStop_ = false;
  serverThread_ = startThread([this]() {
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == INVALID_SOCKET) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    addr.sin_port = htons(80);
    if (bind(ls, (sockaddr*)&addr, sizeof addr) != 0 || listen(ls, 16) != 0) {
      logLine("Không mở được cổng 80 (đang bị chương trình khác dùng?) - trang cảnh báo sẽ không hiển thị.");
      closesocket(ls);
      return;
    }
    logLine("Máy chủ trang cảnh báo đang chạy tại 127.0.0.1:80");
    while (!serverStop_ && !g_stop) {
      fd_set rs;
      FD_ZERO(&rs);
      FD_SET(ls, &rs);
      timeval tv{0, 500000};
      if (select(0, &rs, nullptr, nullptr, &tv) <= 0) continue;
      SOCKET c = accept(ls, nullptr, nullptr);
      if (c == INVALID_SOCKET) continue;
      DWORD to = 2000;
      setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof to);
      char buf[4096];
      int n = recv(c, buf, sizeof buf - 1, 0);
      std::string host;
      if (n > 0) {
        std::string req(buf, (size_t)n), lreq = lower(req);
        size_t p = lreq.find("\r\nhost:");
        if (p != std::string::npos) {
          size_t e = req.find("\r\n", p + 2);
          host = trim(req.substr(p + 7, e == std::string::npos ? std::string::npos : e - p - 7));
          if (host.size() > 100) host.resize(100);
        }
        std::string page = buildPage(host);  // host đã được htmlEscape bên trong
        send(c, page.data(), (int)page.size(), 0);
      }
      shutdown(c, SD_SEND);
      closesocket(c);
    }
    closesocket(ls);
  });
}

void WebBlocker::stopServer() {
  serverStop_ = true;
  if (serverThread_) {
    WaitForSingleObject(serverThread_, 3000);
    CloseHandle(serverThread_);
    serverThread_ = nullptr;
  }
}

}  // namespace nbdh
