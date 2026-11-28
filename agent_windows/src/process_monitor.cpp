#include "process_monitor.hpp"

#include <tlhelp32.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <bcrypt.h>

#ifndef WTD_CACHE_ONLY_URL_RETRIEVAL
#define WTD_CACHE_ONLY_URL_RETRIEVAL 0x00001000
#endif

namespace nbdh {

std::wstring imagePathOfPid(DWORD pid) {
  HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!h) return {};
  wchar_t buf[MAX_PATH * 4];
  DWORD n = (DWORD)(sizeof(buf) / sizeof(buf[0]));
  std::wstring out;
  if (QueryFullProcessImageNameW(h, 0, buf, &n)) out.assign(buf, n);
  CloseHandle(h);
  return out;
}

std::string baseNameLower(const std::wstring& path) {
  size_t k = path.find_last_of(L"\\/");
  return lower(toUtf8(k == std::wstring::npos ? path : path.substr(k + 1)));
}

std::vector<ProcInfo> ProcessMonitor::snapshot() {
  std::vector<ProcInfo> out;
  HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (s == INVALID_HANDLE_VALUE) return out;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe)) {
    if (pe.th32ProcessID <= 4) continue;
    std::wstring path = imagePathOfPid(pe.th32ProcessID);
    if (path.empty()) continue;
    ProcInfo pi;
    pi.pid = pe.th32ProcessID;
    pi.exeLower = baseNameLower(path);
    pi.path = std::move(path);
    out.push_back(std::move(pi));
  }
  CloseHandle(s);
  return out;
}

// ---- SHA-256 bằng bcrypt.h --------------------------------------------------------------
static bool sha256File(const std::wstring& path, std::string& hex) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  bool ok = false;
  DWORD objLen = 0, hashLen = 0, cb = 0;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
      BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(DWORD), &cb, 0) == 0 &&
      BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof(DWORD), &cb, 0) == 0) {
    std::vector<UCHAR> obj(objLen);
    if (BCryptCreateHash(alg, &h, obj.data(), objLen, nullptr, 0, 0) == 0) {
      std::vector<UCHAR> buf(1 << 16);
      bool good = true;
      for (;;) {
        DWORD rd = 0;
        if (!ReadFile(f, buf.data(), (DWORD)buf.size(), &rd, nullptr)) { good = false; break; }
        if (rd == 0) break;
        if (BCryptHashData(h, buf.data(), rd, 0) != 0) { good = false; break; }
      }
      std::vector<UCHAR> out(hashLen);
      if (good && BCryptFinishHash(h, out.data(), hashLen, 0) == 0) {
        static const char* d = "0123456789abcdef";
        hex.clear();
        for (UCHAR c : out) { hex += d[c >> 4]; hex += d[c & 15]; }
        ok = true;
      }
      BCryptDestroyHash(h);
    }
  }
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  CloseHandle(f);
  return ok;
}

// ---- Chữ ký số bằng WinVerifyTrust ------------------------------------------------------
static bool trustCheck(WINTRUST_DATA& wd) {
  GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
  wd.dwStateAction = WTD_STATEACTION_VERIFY;
  LONG r = WinVerifyTrust(nullptr, &action, &wd);
  wd.dwStateAction = WTD_STATEACTION_CLOSE;
  WinVerifyTrust(nullptr, &action, &wd);
  return r == ERROR_SUCCESS;
}

static bool verifyEmbedded(const std::wstring& path) {
  WINTRUST_FILE_INFO fi{};
  fi.cbStruct = sizeof(fi);
  fi.pcwszFilePath = path.c_str();
  WINTRUST_DATA wd{};
  wd.cbStruct = sizeof(wd);
  wd.dwUIChoice = WTD_UI_NONE;
  wd.fdwRevocationChecks = WTD_REVOKE_NONE;
  wd.dwUnionChoice = WTD_CHOICE_FILE;
  wd.pFile = &fi;
  wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
  return trustCheck(wd);
}

// File hệ thống của Windows thường ký bằng catalog (.cat) thay vì chữ ký nhúng.
static bool verifyCatalog(const std::wstring& path) {
  HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  bool ok = false;
  HCATADMIN adm = nullptr;
  if (CryptCATAdminAcquireContext(&adm, nullptr, 0)) {
    DWORD hl = 0;
    CryptCATAdminCalcHashFromFileHandle(f, &hl, nullptr, 0);
    if (hl) {
      std::vector<BYTE> hash(hl);
      if (CryptCATAdminCalcHashFromFileHandle(f, &hl, hash.data(), 0)) {
        HCATINFO ci = CryptCATAdminEnumCatalogFromHash(adm, hash.data(), hl, 0, nullptr);
        if (ci) {
          CATALOG_INFO info{};
          info.cbStruct = sizeof(info);
          if (CryptCATCatalogInfoFromContext(ci, &info, 0)) {
            std::wstring tag;
            static const wchar_t* d = L"0123456789ABCDEF";
            for (BYTE b : hash) { tag += d[b >> 4]; tag += d[b & 15]; }
            WINTRUST_CATALOG_INFO wc{};
            wc.cbStruct = sizeof(wc);
            wc.pcwszCatalogFilePath = info.wszCatalogFile;
            wc.pcwszMemberTag = tag.c_str();
            wc.pcwszMemberFilePath = path.c_str();
            wc.hMemberFile = f;
            wc.pbCalculatedFileHash = hash.data();
            wc.cbCalculatedFileHash = hl;
            wc.hCatAdmin = adm;
            WINTRUST_DATA wd{};
            wd.cbStruct = sizeof(wd);
            wd.dwUIChoice = WTD_UI_NONE;
            wd.fdwRevocationChecks = WTD_REVOKE_NONE;
            wd.dwUnionChoice = WTD_CHOICE_CATALOG;
            wd.pCatalog = &wc;
            wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
            ok = trustCheck(wd);
          }
          CryptCATAdminReleaseCatalogContext(adm, ci, 0);
        }
      }
    }
    CryptCATAdminReleaseContext(adm, 0);
  }
  CloseHandle(f);
  return ok;
}

static bool verifySignature(const std::wstring& path) { return verifyEmbedded(path) || verifyCatalog(path); }

const FileInfo& ProcessMonitor::fileInfo(const std::wstring& path, bool needHash, bool needSig) {
  if (cache_.size() > 4096) cache_.clear();
  WIN32_FILE_ATTRIBUTE_DATA d{};
  ULONGLONG size = 0;
  FILETIME mt{};
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) {
    size = ((ULONGLONG)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    mt = d.ftLastWriteTime;
  }
  FileInfo& fi = cache_[path];
  // Cache theo đường dẫn; tính lại nếu file bị thay (khác kích thước/ngày sửa) -> tối ưu CPU.
  if (fi.size != size || fi.mtime.dwLowDateTime != mt.dwLowDateTime || fi.mtime.dwHighDateTime != mt.dwHighDateTime) {
    fi = FileInfo();
    fi.size = size;
    fi.mtime = mt;
  }
  if (needHash && !fi.haveHash) {
    fi.haveHash = true;  // đánh dấu đã thử để không lặp lại khi file không đọc được
    if (size <= (ULONGLONG)512 * 1024 * 1024) sha256File(path, fi.sha256);
  }
  if (needSig && !fi.haveSig) {
    fi.haveSig = true;
    fi.signedValid = verifySignature(path);
  }
  return fi;
}

// ---- ProcessBlocker ---------------------------------------------------------------------
static bool isProtected(const std::string& exe) {
  static const char* kProtected[] = {"csrss.exe", "wininit.exe", "winlogon.exe", "services.exe", "lsass.exe", "svchost.exe",
                                     "smss.exe", "dwm.exe", "explorer.exe", "taskmgr.exe", "childagent.exe", "system"};
  for (const char* p : kProtected) if (exe == p) return true;
  return false;
}

void ProcessBlocker::enforce(const Policy& p, bool quotaExhausted, const BlockedCb& cb) {
  if (!p.valid) return;
  bool needHash = false;
  for (const auto& r : p.rules) if (!r.sha256.empty()) needHash = true;
  SYSTEMTIME st;
  GetLocalTime(&st);
  const DWORD self = GetCurrentProcessId();

  for (const auto& pi : mon_.snapshot()) {
    if (pi.pid == self || isProtected(pi.exeLower)) continue;
    std::string sha;
    if (needHash) sha = mon_.fileInfo(pi.path, true, false).sha256;

    std::string reason;
    for (const auto& r : p.rules) {
      bool nameHit = !r.appName.empty() && r.appName == pi.exeLower;
      bool hashHit = !r.sha256.empty() && !sha.empty() && r.sha256 == sha;
      if (!nameHit && !hashHit) continue;
      if (r.isBlocked) {
        reason = "đã bị bố mẹ khóa";
        if (hashHit && !nameHit) reason += " (nhận diện bằng mã SHA-256 dù tệp đã đổi tên)";
      } else if (!inWindow(r.startHour, r.endHour, st.wHour)) {
        reason = "chỉ được dùng từ " + std::to_string(r.startHour) + "h đến " + std::to_string(r.endHour) + "h";
      } else if (r.requireValidSignature && !mon_.fileInfo(pi.path, false, true).signedValid) {
        reason = "chưa có chữ ký số hợp lệ";
      }
      if (!reason.empty()) break;
    }
    if (reason.empty() && quotaExhausted) {
      bool known = false;
      std::string cat = categoryOf(p, pi.exeLower, &known);
      if (known && (cat == "game" || cat == "leisure")) reason = "đã hết quỹ thời gian giải trí hôm nay";
    }
    if (reason.empty()) continue;

    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pi.pid);
    if (!h) { logLine("Không thể đóng " + pi.exeLower + " (thiếu quyền)"); continue; }
    BOOL killed = TerminateProcess(h, 1);
    CloseHandle(h);
    if (!killed) continue;
    if (sha.empty()) sha = mon_.fileInfo(pi.path, true, false).sha256;
    logLine("Đã đóng " + pi.exeLower + " - " + reason);
    if (cb) cb(pi.exeLower, reason, sha);
  }
}

}  // namespace nbdh
