#pragma once
// Cấu trúc chính sách do Sync Server gửi xuống + kho lưu dùng chung giữa các luồng.
#include "common.hpp"
#include "json.hpp"

namespace nbdh {

struct AppRule {
  std::string appName;  // chữ thường, ví dụ "game.exe"
  std::string sha256;   // 64 hex chữ thường hoặc rỗng
  std::string category; // study | leisure | game | ""
  bool isBlocked = false;
  bool requireValidSignature = false;
  int startHour = 0, endHour = 24;
};

struct Decision {
  int id = 0;
  std::string status, type, appName;
  int minutes = 0;
};

struct Policy {
  bool valid = false;
  int dailyLimitMin = 0, leisureLimitMin = 0, bonusMin = 0;  // 0 = không giới hạn
  long long todaySec = 0, leisureSec = 0;                    // số liệu đã lưu trên server
  bool safeSearch = false;
  std::vector<std::string> blockedDomains;
  std::vector<AppRule> rules;
  std::map<std::string, std::string> categoryMap;  // tên exe (chữ thường) -> nhóm
  std::vector<Decision> decisions;
};

inline bool parsePolicy(const std::string& text, Policy& out) {
  json::Value root;
  if (!json::parse(text, root) || root.type != json::Value::Obj) return false;
  Policy p;
  p.valid = true;
  p.dailyLimitMin = (int)root.at("dailyLimitMin").num();
  p.leisureLimitMin = (int)root.at("leisureLimitMin").num();
  p.bonusMin = (int)root.at("bonusMin").num();
  p.todaySec = (long long)root.at("todaySec").num();
  p.leisureSec = (long long)root.at("leisureSec").num();
  p.safeSearch = root.at("safeSearch").boolean();
  for (auto& v : root.at("blockedDomains").a) p.blockedDomains.push_back(lower(v.str()));
  for (auto& v : root.at("appRules").a) {
    AppRule r;
    r.appName = lower(v.at("appName").str());
    r.sha256 = lower(v.at("sha256").str());
    r.category = v.at("category").str();
    r.isBlocked = v.at("isBlocked").boolean();
    r.requireValidSignature = v.at("requireValidSignature").boolean();
    r.startHour = (int)v.at("startHour").num(0);
    r.endHour = (int)v.at("endHour").num(24);
    p.rules.push_back(std::move(r));
  }
  for (auto& kv : root.at("categoryMap").o) p.categoryMap[lower(kv.first)] = kv.second.str();
  for (auto& v : root.at("decisions").a) {
    Decision d;
    d.id = (int)v.at("id").num();
    d.status = v.at("status").str();
    d.type = v.at("type").str();
    d.appName = v.at("appName").str();
    d.minutes = (int)v.at("minutes").num();
    p.decisions.push_back(std::move(d));
  }
  out = std::move(p);
  return true;
}

// Nhóm của một tiến trình. known=false nghĩa là chưa được phân loại (tính tạm là "leisure",
// nhưng không bao giờ bị tự động đóng chỉ vì hết quỹ giải trí).
inline std::string categoryOf(const Policy& p, const std::string& exeLower, bool* known = nullptr) {
  auto it = p.categoryMap.find(exeLower);
  if (known) *known = (it != p.categoryMap.end());
  return it == p.categoryMap.end() ? "leisure" : it->second;
}

inline bool inWindow(int startHour, int endHour, int hour) {
  if (startHour == endHour) return true;
  if (startHour < endHour) return hour >= startHour && hour < endHour;
  return hour >= startHour || hour < endHour;  // khung giờ qua nửa đêm
}

class PolicyStore {
 public:
  Policy get() { Guard g(m_); return p_; }
  void set(Policy p) { Guard g(m_); p_ = std::move(p); }
 private:
  Mutex m_;
  Policy p_;
};

}  // namespace nbdh
