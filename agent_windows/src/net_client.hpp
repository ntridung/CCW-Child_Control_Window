#pragma once
#include "common.hpp"
#include "policy.hpp"

namespace nbdh {

struct AgentConfig {
  std::string serverUrl = "http://127.0.0.1:8080";
  std::string apiKey = "agent-secret";
};
// Đọc agent.ini cạnh file .exe (server=..., key=...). Biến môi trường NBDH_SERVER / NBDH_KEY ghi đè.
AgentConfig loadConfig();

struct UsageItem {
  std::string app, category;
  long long seconds = 0;
};

class NetClient {
 public:
  explicit NetClient(AgentConfig cfg) : cfg_(std::move(cfg)) {}
  bool fetchPolicy(std::string& raw);  // GET /api/policy
  bool sendUsage(const std::vector<UsageItem>& items);  // POST /api/usage
  // POST /api/request: type = "time" | "app"
  bool sendRequest(const std::string& type, const std::string& app, const std::string& sha256,
                   int minutes, const std::string& reason, std::string& err);
  const AgentConfig& config() const { return cfg_; }
 private:
  bool http(const wchar_t* method, const std::string& path, const std::string& body, int& status, std::string& resp);
  AgentConfig cfg_;
};

}  // namespace nbdh
