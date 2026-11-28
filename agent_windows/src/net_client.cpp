#include "net_client.hpp"

#include <winhttp.h>

namespace nbdh {

AgentConfig loadConfig() {
  AgentConfig c;
  FILE* f = _wfopen((exeDir() + L"agent.ini").c_str(), L"rb");
  if (f) {
    char line[1024];
    while (fgets(line, sizeof line, f)) {
      std::string s = trim(line);
      if (s.empty() || s[0] == ';' || s[0] == '#') continue;
      size_t eq = s.find('=');
      if (eq == std::string::npos) continue;
      std::string k = lower(trim(s.substr(0, eq))), v = trim(s.substr(eq + 1));
      if (k == "server" && !v.empty()) c.serverUrl = v;
      else if (k == "key" && !v.empty()) c.apiKey = v;
    }
    fclose(f);
  }
  if (const char* e = getenv("NBDH_SERVER")) c.serverUrl = e;
  if (const char* e = getenv("NBDH_KEY")) c.apiKey = e;
  while (!c.serverUrl.empty() && c.serverUrl.back() == '/') c.serverUrl.pop_back();
  return c;
}

namespace {
struct Handle {
  HINTERNET h;
  explicit Handle(HINTERNET x) : h(x) {}
  ~Handle() { if (h) WinHttpCloseHandle(h); }
};
}  // namespace

bool NetClient::http(const wchar_t* method, const std::string& path, const std::string& body, int& status, std::string& resp) {
  status = 0;
  resp.clear();
  std::wstring wurl = toWide(cfg_.serverUrl);
  wchar_t host[256] = {0}, basePath[1024] = {0};
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  uc.lpszHostName = host;
  uc.dwHostNameLength = 255;
  uc.lpszUrlPath = basePath;
  uc.dwUrlPathLength = 1023;
  if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) return false;

  Handle session(WinHttpOpen(L"NguoiBanDongHanh-Agent/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
  if (!session.h) return false;
  WinHttpSetTimeouts(session.h, 3000, 3000, 5000, 5000);
  Handle conn(WinHttpConnect(session.h, host, uc.nPort, 0));
  if (!conn.h) return false;

  std::wstring base = basePath;
  while (!base.empty() && base.back() == L'/') base.pop_back();
  std::wstring full = base + toWide(path);
  DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  Handle req(WinHttpOpenRequest(conn.h, method, full.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
  if (!req.h) return false;

  std::wstring headers = L"Content-Type: application/json\r\nX-Api-Key: " + toWide(cfg_.apiKey) + L"\r\n";
  if (!WinHttpSendRequest(req.h, headers.c_str(), (DWORD)-1L, body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                          (DWORD)body.size(), (DWORD)body.size(), 0))
    return false;
  if (!WinHttpReceiveResponse(req.h, nullptr)) return false;

  DWORD code = 0, sz = sizeof(code);
  WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
  status = (int)code;
  for (;;) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) break;
    std::string buf(avail, '\0');
    DWORD rd = 0;
    if (!WinHttpReadData(req.h, buf.data(), avail, &rd) || rd == 0) break;
    resp.append(buf.data(), rd);
    if (resp.size() > 4 * 1024 * 1024) break;
  }
  return true;
}

bool NetClient::fetchPolicy(std::string& raw) {
  int st = 0;
  if (!http(L"GET", "/api/policy", "", st, raw)) return false;
  return st == 200;
}

bool NetClient::sendUsage(const std::vector<UsageItem>& items) {
  if (items.empty()) return true;
  std::string body = "{\"items\":[";
  for (size_t i = 0; i < items.size(); i++) {
    if (i) body += ",";
    body += "{\"app\":\"" + json::escape(items[i].app) + "\",\"category\":\"" + json::escape(items[i].category) +
            "\",\"seconds\":" + std::to_string(items[i].seconds) + "}";
  }
  body += "]}";
  int st = 0;
  std::string resp;
  return http(L"POST", "/api/usage", body, st, resp) && st == 200;
}

bool NetClient::sendRequest(const std::string& type, const std::string& app, const std::string& sha256, int minutes,
                            const std::string& reason, std::string& err) {
  std::string body = "{\"type\":\"" + json::escape(type) + "\",\"appName\":\"" + json::escape(app) + "\",\"sha256\":\"" +
                     json::escape(sha256) + "\",\"minutes\":" + std::to_string(minutes) + ",\"reason\":\"" + json::escape(reason) + "\"}";
  int st = 0;
  std::string resp;
  if (!http(L"POST", "/api/request", body, st, resp)) { err = "Không kết nối được tới máy chủ của bố mẹ."; return false; }
  if (st == 200) return true;
  json::Value v;
  err = (json::parse(resp, v) && v.at("detail").type == json::Value::Str) ? v.at("detail").str() : ("Máy chủ trả về mã " + std::to_string(st));
  return false;
}

}  // namespace nbdh
