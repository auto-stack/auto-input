// AutoInput Linux - UDS shared-engine client (PLAN-021).
#ifndef AUTOIME_LINUX_ENGINE_CLIENT_H_
#define AUTOIME_LINUX_ENGINE_CLIENT_H_

#include <cstdint>
#include <string>
#include <vector>

#include "linux_rime_engine.h"
#include "neural_job.h"
#include "protocol.h"
#include "user_settings.h"

namespace autoime {
namespace linux_engine {

class UdsEngineClient {
 public:
  UdsEngineClient() = default;
  ~UdsEngineClient();
  UdsEngineClient(const UdsEngineClient&) = delete;
  UdsEngineClient& operator=(const UdsEngineClient&) = delete;

  void SetRuntimeDir(const std::string& dir) { runtime_dir_ = dir; }
  void SetInstance(const std::string& instance) { instance_ = instance; }
  void SetEngineExe(const std::string& path) { engine_exe_ = path; }

  bool Connect(std::string* error);
  bool ConnectOrSpawn(const std::vector<std::string>& extra_args,
                      std::string* error);
  void Disconnect();
  bool connected() const { return fd_ >= 0; }
  uint32_t capabilities() const { return capabilities_; }
  const std::string& engine_version() const { return engine_version_; }
  const std::string& resources_version() const { return resources_version_; }

  bool Ping(uint64_t* tick_ms, std::string* error);
  bool Shutdown(std::string* error);

  bool CreateSession(uint64_t* session, std::string* error);
  bool DestroySession(uint64_t session, std::string* error);
  bool ProcessKey(uint64_t session, int keysym, int mods, bool* consumed,
                  std::string* error);
  bool GetContext(uint64_t session, Utf8Snapshot* snapshot, bool* session_ok,
                  std::string* error);
  bool GetStatus(uint64_t session, EngineStatus* status, std::string* error);
  bool SetOption(uint64_t session, const std::string& name, bool value,
                 std::string* error);
  bool Select(uint64_t session, int page_index, uint64_t version,
              bool require_complete, bool* ok, std::string* error);
  bool Commit(uint64_t session, bool* has_commit, std::string* text_utf8,
              uint64_t* token, std::string* error);
  bool Clear(uint64_t session, std::string* error);
  bool Confirm(uint64_t session, uint64_t token, bool accepted,
               std::string* error);
  bool Forget(uint64_t session, const std::string& code,
              const std::string& text, std::string* error);
  bool ToggleSegment(uint64_t session, uint64_t version, bool* toggled,
                     std::string* error);
  bool ForgetLearnedCandidate(uint64_t session, uint64_t version, int index,
                              bool* forgotten, std::string* error);
  bool Deploy(const std::string& resources_dir, const std::string& user_dir,
              bool* ok, bool* fallback, bool* disabled, std::string* schema,
              std::string* version, std::string* detail, std::string* error);
  bool SettingsGet(UserSettings* out, std::string* error);
  bool SettingsSet(const UserSettings& in, UserSettings* out,
                   std::string* error);
  bool ToggleProgrammerMode(bool* ok, std::string* error);
  bool LookupOffline(LookupKind kind, const std::string& code, uint32_t page,
                     bool* ok, bool* more, std::vector<std::string>* items,
                     std::string* error);
  bool NeuralContext(uint64_t session, uint8_t clear, const std::string& text,
                     bool* ok, std::string* error);
  bool ReadNeuralPool(uint64_t session, autoime::NeuralPool* out,
                      std::string* error);
  bool NeuralSelect(uint64_t session, uint8_t action,
                    const autoime::NativeCandidateIdentity& id,
                    autoime::NeuralSelectStatus* status, std::string* error);
  bool NeuralPinyinMatch(uint64_t session, const std::string& code,
                         const std::string& text, bool* match, bool* supported,
                         std::string* error);
  bool NeuralRerankRequest(uint64_t session, uint64_t version,
                           uint64_t client_token, autoime::NeuralRerankStatus* status,
                           uint64_t* job_id, std::string* error);
  bool NeuralRerankPoll(uint64_t session, uint64_t job_id, uint64_t expected_version,
                        autoime::NeuralJobResult* out, std::string* error);

 private:
  bool Hello(std::string* error);
  bool Call(ipc::Op req_op, ipc::Op expected_reply, uint64_t session,
            const std::string& req_payload, std::string* reply_payload,
            std::string* error);

  int fd_ = -1;
  std::string runtime_dir_;
  std::string instance_;
  std::string engine_exe_;
  uint32_t capabilities_ = 0;
  std::string engine_version_;
  std::string resources_version_;
};

}  // namespace linux_engine
}  // namespace autoime

#endif  // AUTOIME_LINUX_ENGINE_CLIENT_H_
