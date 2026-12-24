// AutoInput F4 assistant background adapter (PLAN-026).
// Talks to a local loopback aaid over canonical /v1/chat/completions only.
// Never logs prompt or completion text, never stores provider API keys, and
// never falls back across providers outside a single-entry model_chain.
#ifndef AUTOIME_ENGINE_AI_ASSISTANT_H_
#define AUTOIME_ENGINE_AI_ASSISTANT_H_

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "../../core/user_settings.h"

namespace autoime {

enum class AiAction { kCorrect = 0, kConcise, kPolish, kTranslate, kContinue, kAsk, kVoiceTidy };
constexpr size_t kAiActionCount = 6;  // six-button grid 1..6; kVoiceTidy is voice-only
const wchar_t* AiActionLabel(AiAction action);
const char* AiActionInstruction(AiAction action);

enum class AiLocation { kLocal = 0, kRemote = 1 };

enum class AiResultStatus {
  kOk = 0,
  kUnavailable,
  kDenied,
  kTimeout,
  kCancelled,
  kHttpError,
  kInvalidResponse,
  kBoundaryUnverified,
};

struct AiRequest {
  AiAction action = AiAction::kCorrect;
  AiLocation location = AiLocation::kLocal;
  std::string input_utf8;
  UserSettings settings;
  std::string daemon_url_override;
  std::string config_path_override;
  uint32_t budget_ms = 8000;
  uint32_t health_timeout_ms = 500;
};

struct AiResponse {
  AiResultStatus status = AiResultStatus::kUnavailable;
  std::string text_utf8;
  std::string code;
  std::string provider;
  std::string model;
  std::string served_model;
  std::string endpoint;
  uint32_t http_status = 0;
  uint64_t elapsed_ms = 0;
};

std::string DefaultAaidConfigPath();
std::string BuildAiCompletionJson(const AiRequest& request,
                                  const std::string& provider,
                                  const std::string& model);
bool ParseAiCompletionResponse(const std::string& body,
                               std::string* content_utf8,
                               std::string* served_model,
                               std::string* error_code);

// Synchronous request body — call on a background thread only.
AiResponse ExecuteAiRequest(const AiRequest& request,
                            const std::atomic<bool>* cancel_flag);
std::wstring AiStatusMessage(const AiResponse& response);

// Number of detached worker threads currently running ExecuteAiRequest.
// Consumed by DllCanUnloadNow so the DLL image cannot unload under a worker.
int AiActiveWorkerCount();

class AiJobCenter {
 public:
  AiJobCenter();
  ~AiJobCenter();
  AiJobCenter(const AiJobCenter&) = delete;
  AiJobCenter& operator=(const AiJobCenter&) = delete;

  uint64_t Start(const AiRequest& request);
  bool Poll(uint64_t id, AiResponse* out);
  void Cancel(uint64_t id);
  void CancelAll();
  void ForgetOther(uint64_t keep_id);
  size_t PendingCount() const;

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace autoime

#endif  // AUTOIME_ENGINE_AI_ASSISTANT_H_
