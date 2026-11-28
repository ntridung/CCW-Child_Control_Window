#pragma once
// Tiện ích dùng chung: UTF-8 <-> UTF-16, khóa, luồng Win32 thuần (không cần pthread), ghi log.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace nbdh {

inline std::atomic<bool> g_stop{false};

inline std::string toUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}
inline std::wstring toWide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
inline std::string lower(std::string s) {
  for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  return s;
}
inline std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// Khóa bọc CRITICAL_SECTION (tránh phụ thuộc winpthreads khi liên kết tĩnh).
class Mutex {
 public:
  Mutex() { InitializeCriticalSection(&cs_); }
  ~Mutex() { DeleteCriticalSection(&cs_); }
  Mutex(const Mutex&) = delete;
  Mutex& operator=(const Mutex&) = delete;
  void lock() { EnterCriticalSection(&cs_); }
  void unlock() { LeaveCriticalSection(&cs_); }
 private:
  CRITICAL_SECTION cs_;
};
class Guard {
 public:
  explicit Guard(Mutex& m) : m_(m) { m_.lock(); }
  ~Guard() { m_.unlock(); }
  Guard(const Guard&) = delete;
  Guard& operator=(const Guard&) = delete;
 private:
  Mutex& m_;
};

inline DWORD WINAPI threadThunk(LPVOID p) {
  std::unique_ptr<std::function<void()>> fn(static_cast<std::function<void()>*>(p));
  (*fn)();
  return 0;
}
inline HANDLE startThread(std::function<void()> fn) {
  auto* p = new std::function<void()>(std::move(fn));
  HANDLE h = CreateThread(nullptr, 0, threadThunk, p, 0, nullptr);
  if (!h) delete p;
  return h;
}
// Ngủ theo từng lát 100ms để thoát nhanh khi g_stop được bật.
inline void sleepInterruptible(DWORD ms) {
  for (DWORD t = 0; t < ms && !g_stop; t += 100) Sleep(100);
}

inline std::wstring exeDir() {
  wchar_t buf[MAX_PATH * 2];
  DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
  std::wstring p(buf, n);
  size_t k = p.find_last_of(L"\\/");
  return k == std::wstring::npos ? L".\\" : p.substr(0, k + 1);
}

inline void logLine(const std::string& msg) {
  static Mutex m;
  Guard g(m);
  std::wstring path = exeDir() + L"agent.log";
  WIN32_FILE_ATTRIBUTE_DATA d;
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d) && d.nFileSizeLow > 1024 * 1024)
    MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
  FILE* f = _wfopen(path.c_str(), L"ab");
  if (!f) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  char ts[48];
  snprintf(ts, sizeof ts, "[%04d-%02d-%02d %02d:%02d:%02d] ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  fputs(ts, f);
  fputs(msg.c_str(), f);
  fputs("\r\n", f);
  fclose(f);
}

}  // namespace nbdh
