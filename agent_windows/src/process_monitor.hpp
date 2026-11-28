#pragma once
#include "common.hpp"
#include "policy.hpp"

namespace nbdh {

struct ProcInfo {
  DWORD pid = 0;
  std::wstring path;     // đường dẫn gốc từ QueryFullProcessImageNameW
  std::string exeLower;  // tên file chữ thường (UTF-8)
};

struct FileInfo {
  std::string sha256;
  bool haveHash = false;
  bool signedValid = false;
  bool haveSig = false;
  ULONGLONG size = 0;
  FILETIME mtime{};
};

std::wstring imagePathOfPid(DWORD pid);
std::string baseNameLower(const std::wstring& path);

// Liệt kê tiến trình + tính SHA-256 (BCrypt) + xác thực chữ ký số (WinVerifyTrust), có cache theo đường dẫn.
class ProcessMonitor {
 public:
  std::vector<ProcInfo> snapshot();
  const FileInfo& fileInfo(const std::wstring& path, bool needHash, bool needSig);
 private:
  std::map<std::wstring, FileInfo> cache_;
};

// Quyết định & thực thi chặn (TerminateProcess): theo SHA-256/tên, khung giờ, chữ ký số, hết quỹ thời gian.
class ProcessBlocker {
 public:
  using BlockedCb = std::function<void(const std::string& exe, const std::string& reason, const std::string& sha256)>;
  explicit ProcessBlocker(ProcessMonitor& m) : mon_(m) {}
  void enforce(const Policy& p, bool quotaExhausted, const BlockedCb& cb);
 private:
  ProcessMonitor& mon_;
};

}  // namespace nbdh
