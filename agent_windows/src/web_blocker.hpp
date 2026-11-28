#pragma once
#include "common.hpp"

namespace nbdh {

// Chặn web theo tên miền bằng file hosts + máy chủ HTTP cục bộ (cổng 80) hiển thị trang giáo dục.
// KHÔNG giải mã HTTPS, KHÔNG ghi lịch sử truy cập.
class WebBlocker {
 public:
  // Ghi lại khối "NGUOI_BAN_DONG_HANH" trong hosts nếu nội dung thay đổi. Trả về false nếu không ghi được.
  bool apply(const std::vector<std::string>& domains, bool safeSearch);
  void clear();         // gỡ khối của chúng ta khỏi hosts (khi agent thoát)
  void startServer();   // mini HTTP server 127.0.0.1:80
  void stopServer();
 private:
  std::string readHosts();
  bool writeHosts(const std::string& content);
  void flushDns();
  std::string resolveV4(const std::string& host);
  std::map<std::string, std::pair<std::string, ULONGLONG>> dnsCache_;  // host -> (ip, thời điểm)
  HANDLE serverThread_ = nullptr;
  std::atomic<bool> serverStop_{false};
  bool warnedNoAdmin_ = false;
};

}  // namespace nbdh
