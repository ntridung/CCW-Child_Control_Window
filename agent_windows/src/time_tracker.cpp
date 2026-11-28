#include "time_tracker.hpp"

#include "process_monitor.hpp"

namespace nbdh {

static bool ignored(const std::string& exe) {
  static const char* kIgnore[] = {"explorer.exe", "lockapp.exe", "searchhost.exe", "searchapp.exe", "shellexperiencehost.exe",
                                  "startmenuexperiencehost.exe", "applicationframehost.exe", "childagent.exe", "logonui.exe"};
  for (const char* i : kIgnore) if (exe == i) return true;
  return false;
}

void TimeTracker::tick(const Policy&) {
  LASTINPUTINFO li{};
  li.cbSize = sizeof(li);
  if (!GetLastInputInfo(&li)) return;
  DWORD idleMs = GetTickCount() - li.dwTime;  // số học unsigned: an toàn khi tick quay vòng
  if (idleMs > 60 * 1000) return;             // đang rảnh -> không tính
  HWND fg = GetForegroundWindow();
  if (!fg) return;
  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  if (!pid) return;
  std::string exe = baseNameLower(imagePathOfPid(pid));
  if (exe.empty() || ignored(exe)) return;
  Guard g(m_);
  sec_[exe] += 1;
}

void TimeTracker::takePending(std::vector<UsageItem>& out, const Policy& p) {
  Guard g(m_);
  for (auto& kv : sec_) {
    if (kv.second <= 0) continue;
    UsageItem it;
    it.app = kv.first;
    it.category = categoryOf(p, kv.first);
    it.seconds = kv.second;
    out.push_back(std::move(it));
  }
  sec_.clear();
}

void TimeTracker::restore(const std::vector<UsageItem>& items) {
  Guard g(m_);
  for (const auto& it : items) sec_[it.app] += it.seconds;
}

long long TimeTracker::pendingTotalSec() {
  Guard g(m_);
  long long t = 0;
  for (auto& kv : sec_) t += kv.second;
  return t;
}

long long TimeTracker::pendingLeisureSec(const Policy& p) {
  Guard g(m_);
  long long t = 0;
  for (auto& kv : sec_) {
    std::string c = categoryOf(p, kv.first);
    if (c == "leisure" || c == "game") t += kv.second;
  }
  return t;
}

}  // namespace nbdh
