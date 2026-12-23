// Controlled OpenAI-compatible HTTP provider and real aaid process (PLAN-026).
// Test-only helper for autoime_fixture. Never opens network listeners beyond
// 127.0.0.1 ephemeral ports and stops all threads before returning.
#ifndef AUTOIME_AI_PROVIDER_FIXTURE_H_
#define AUTOIME_AI_PROVIDER_FIXTURE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace autoime {
namespace test {

struct ProviderRequest {
  std::string path;
  std::string body;
  uint64_t at_ms = 0;
};

class ControlledProvider {
 public:
  ControlledProvider();
  ~ControlledProvider();
  ControlledProvider(const ControlledProvider&) = delete;
  ControlledProvider& operator=(const ControlledProvider&) = delete;

  bool Start();
  void Stop();
  uint16_t port() const { return port_; }
  std::string base_url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/v1"; }
  std::string url() const { return "http://127.0.0.1:" + std::to_string(port_); }

  void SetResponse(int status, const std::string& content_utf8);
  void SetRawResponse(int status, const std::string& body);
  void SetDelayMs(uint32_t ms);
  void SetCloseConnection(bool close_it);
  void SetFakeAaid(bool enabled, const std::string& models_body);

  int count() const;
  int CountForPath(const std::string& path_part) const;
  std::vector<ProviderRequest> requests() const;

 private:
  struct State;
  std::shared_ptr<State> state_;
  uint16_t port_ = 0;
};

struct AaidLaunchResult {
  bool ok = false;
  uint64_t ready_ms = 0;
  std::string error;
};

class AaidProcess {
 public:
  AaidProcess() = default;
  ~AaidProcess();
  AaidProcess(const AaidProcess&) = delete;
  AaidProcess& operator=(const AaidProcess&) = delete;

  AaidLaunchResult Start(const std::string& aaid_exe, const std::string& config_path,
                        const std::string& listen_addr,
                        const std::string& log_path);
  void Stop();
  bool running() const;
  std::string url() const { return url_; }

 private:
  void* process_handle_ = nullptr;
  std::string url_;
};

uint16_t AllocateLoopbackPort();
bool ProbeAaidStatus(const std::string& base_url, int timeout_ms);

}  // namespace test
}  // namespace autoime

#endif
