// AutoInput Linux - Fcitx 5 InputMethodEngineV2 addon (PLAN-022 T-02).
#ifndef AUTOIME_LINUX_FCITX5_AUTOINPUT_FCITX5_H_
#define AUTOIME_LINUX_FCITX5_AUTOINPUT_FCITX5_H_

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include <fcitx/addonfactory.h>
#include <fcitx-utils/event.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/instance.h>

#include "engine_client.h"
#include "user_settings.h"
#include "xkb_key_router.h"

namespace autoime {
namespace linux_fcitx5 {

struct AutoInputState : public fcitx::InputContextProperty {
  uint64_t session = 0;
  uint64_t last_version = 0;
  int last_cand_count = 0;
  bool composing = false;
  bool ascii_mode = false;
  XkbKeyRouter router;
  // PLAN-025 neural view/suggestion state (default off unless enabled and supported).
  autoime::NeuralViewModel neural_view;
  autoime::NeuralViewItem neural_sug_item;
  bool neural_has_sug = false;
  bool neural_sug_prediction = false;
  bool neural_supported = true;
  uint64_t neural_job_id = 0;
  uint64_t neural_request_id = 0;
  uint64_t neural_req_version = 0;
  uint64_t neural_last_attempt_version = 0;
  uint64_t neural_client_token = 0;
  uint64_t neural_input_epoch = 0;
  uint64_t neural_context_epoch = 0;
  uint64_t focus_generation = 1;
  size_t native_display_count = 0;
};

class AutoInputEngine : public fcitx::InputMethodEngineV2 {
 public:
  explicit AutoInputEngine(fcitx::Instance* instance);
  ~AutoInputEngine() override;

  std::vector<fcitx::InputMethodEntry> listInputMethods() override;
  void keyEvent(const fcitx::InputMethodEntry& entry,
                fcitx::KeyEvent& keyEvent) override;
  void activate(const fcitx::InputMethodEntry& entry,
                fcitx::InputContextEvent& event) override;
  void deactivate(const fcitx::InputMethodEntry& entry,
                  fcitx::InputContextEvent& event) override;
  void reset(const fcitx::InputMethodEntry& entry,
             fcitx::InputContextEvent& event) override;
  std::string subMode(const fcitx::InputMethodEntry& entry,
                      fcitx::InputContext& inputContext) override;
  std::string subModeLabelImpl(const fcitx::InputMethodEntry& entry,
                               fcitx::InputContext& ic) override;
  std::string subModeIconImpl(const fcitx::InputMethodEntry& entry,
                              fcitx::InputContext& ic) override;

  void SelectCandidateFromUi(fcitx::InputContext* ic, int page_index,
                             uint64_t version);
  void PageFromUi(fcitx::InputContext* ic, bool next);

 private:
  bool EnsureSessionLocked(AutoInputState* state);
  void ClearPanel(fcitx::InputContext* ic, AutoInputState* state);
  void PublishSnapshotLocked(fcitx::InputContext* ic, AutoInputState* state,
                             const linux_engine::Utf8Snapshot& snap);
  void HandleCommitLocked(fcitx::InputContext* ic, uint64_t session);
  bool NeuralEnabled() const { return neural_enabled_; }
  void InvalidateNeuralStateLocked(AutoInputState* state);
  void ClearNeuralContextLocked(uint64_t session, AutoInputState* state);
  bool SelectNeuralIdentityLocked(fcitx::InputContext* ic, AutoInputState* state,
                                  const autoime::NativeCandidateIdentity& id);
  bool SelectNeuralSuggestionLocked(fcitx::InputContext* ic, AutoInputState* state);
  void PollNeuralTimer();
  std::unique_ptr<fcitx::EventSourceTime> neural_timer_;
  bool neural_enabled_ = false;

  fcitx::Instance* instance_ = nullptr;
  fcitx::FactoryFor<AutoInputState> factory_;
  std::mutex mutex_;
  linux_engine::UdsEngineClient client_;
  UserSettingsCache settings_cache_;
  std::chrono::steady_clock::time_point last_connect_fail_{};
  bool has_connect_fail_ = false;
};

class AutoInputEngineFactory : public fcitx::AddonFactory {
 public:
  fcitx::AddonInstance* create(fcitx::AddonManager* manager) override {
    return new AutoInputEngine(manager->instance());
  }
};

}  // namespace linux_fcitx5
}  // namespace autoime

#endif  // AUTOIME_LINUX_FCITX5_AUTOINPUT_FCITX5_H_
