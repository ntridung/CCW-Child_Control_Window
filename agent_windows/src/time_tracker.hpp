#pragma once
#include "common.hpp"
#include "net_client.hpp"
#include "policy.hpp"

namespace nbdh {

// Đếm thời gian hoạt động THỰC TẾ: chỉ tính khi có thao tác chuột/phím trong 60 giây gần nhất (GetLastInputInfo)
// và gán cho tiến trình của cửa sổ đang ở phía trước. Không đọc tiêu đề cửa sổ, không ghi phím gõ.
class TimeTracker {
 public:
  void tick(const Policy& p);  // gọi mỗi giây
  void takePending(std::vector<UsageItem>& out, const Policy& p);
  void restore(const std::vector<UsageItem>& items);
  long long pendingTotalSec();
  long long pendingLeisureSec(const Policy& p);
 private:
  Mutex m_;
  std::map<std::string, long long> sec_;  // tên exe -> giây chưa gửi
};

}  // namespace nbdh
