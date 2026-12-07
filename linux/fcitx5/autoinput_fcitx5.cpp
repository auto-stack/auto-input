// AutoInput Linux - Fcitx 5 InputMethodEngineV2 addon implementation (PLAN-022 T-02).
#include "autoinput_fcitx5.h"

#include <cstdlib>
#include <utility>
#include <vector>

#include <fcitx-utils/capabilityflags.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputpanel.h>
#include <fcitx/text.h>
#include <fcitx/userinterfacemanager.h>

#include "diag.h"

namespace autoime {
namespace linux_fcitx5 {
namespace {

class AutoInputCandidateWord : public fcitx::CandidateWord {
 public:
  AutoInputCandidateWord(AutoInputEngine* engine, int page_index,
                         uint64_t version, fcitx::Text text,
                         fcitx::Text comment)
      : fcitx::CandidateWord(std::move(text)),
        engine_(engine),
        page_index_(page_index),
        version_(version) {
    if (!comment.empty()) setComment(std::move(comment));
  }

  void select(fcitx::InputContext* ic) const override {
    if (engine_ && ic) {
      engine_->SelectCandidateFromUi(ic, page_index_, version_);
    }
  }

 private:
  AutoInputEngine* engine_ = nullptr;
  int page_index_ = 0;
  uint64_t version_ = 0;
};

class AutoInputCandidateList : public fcitx::CandidateList,
                               public fcitx::PageableCandidateList {
 public:
  AutoInputCandidateList(AutoInputEngine* engine,
                         const linux_engine::Utf8Snapshot& snap)
      : engine_(engine),
        cursor_(snap.highlighted),
        has_prev_(snap.page_no > 0),
        has_next_(!snap.is_last_page),
        page_no_(snap.page_no) {
    setPageable(this);
    const size_t n = snap.candidates.size();
    labels_.reserve(n);
    words_.reserve(n);
    for (size_t i = 0; i < n; ++i) {
      const std::string lbl =
          i < snap.labels.size() ? snap.labels[i] : std::to_string(i + 1);
      labels_.emplace_back(lbl + ". ");
      fcitx::Text comment;
      if (i < snap.comments.size() && !snap.comments[i].empty()) {
        comment.append(snap.comments[i]);
      }
      words_.push_back(std::make_unique<AutoInputCandidateWord>(
          engine_, static_cast<int>(i), snap.version,
          fcitx::Text(snap.candidates[i]), std::move(comment)));
    }
  }

  const fcitx::Text& label(int idx) const override { return labels_.at(idx); }
  const fcitx::CandidateWord& candidate(int idx) const override {
    return *words_.at(idx);
  }
  int size() const override { return static_cast<int>(words_.size()); }
  int cursorIndex() const override {
    return (cursor_ >= 0 && cursor_ < size()) ? cursor_ : -1;
  }
  fcitx::CandidateLayoutHint layoutHint() const override {
    return fcitx::CandidateLayoutHint::Horizontal;
  }

  bool hasPrev() const override { return has_prev_; }
  bool hasNext() const override { return has_next_; }
  void prev() override {
    if (engine_) engine_->PageFromUi(nullptr, false);
  }
  void next() override {
    if (engine_) engine_->PageFromUi(nullptr, true);
  }
  bool usedNextBefore() const override { return page_no_ > 0; }

 private:
  AutoInputEngine* engine_ = nullptr;
  int cursor_ = -1;
  bool has_prev_ = false;
  bool has_next_ = false;
  int page_no_ = 0;
  std::vector<fcitx::Text> labels_;
  std::vector<std::unique_ptr<AutoInputCandidateWord>> words_;
};

std::string ResolveEngineBin() {
  const char* env = std::getenv("AUTOIME_ENGINE_BIN");
  if (env && *env) return env;
#ifdef AUTOIME_DEFAULT_ENGINE_BIN
  return AUTOIME_DEFAULT_ENGINE_BIN;
#else
  return "autoime-engine";
#endif
}

}  // namespace

AutoInputEngine::AutoInputEngine(fcitx::Instance* instance)
    : instance_(instance),
      factory_([](fcitx::InputContext&) { return new AutoInputState; }) {
  client_.SetEngineExe(ResolveEngineBin());
  if (instance_) {
    instance_->inputContextManager().registerProperty("autoinputState",
                                                      &factory_);
  }
}

AutoInputEngine::~AutoInputEngine() { client_.Disconnect(); }

std::vector<fcitx::InputMethodEntry> AutoInputEngine::listInputMethods() {
  std::vector<fcitx::InputMethodEntry> entries;
  fcitx::InputMethodEntry entry("autoinput", "AutoInput Pinyin", "zh_CN",
                                "autoinput");
  entry.setLabel("中")
      .setIcon("fcitx-rime")
      .setConfigurable(false);
  entries.push_back(std::move(entry));
  return entries;
}

bool AutoInputEngine::EnsureSessionLocked(AutoInputState* state) {
  if (!state) return false;
  if (!client_.connected()) {
    if (has_connect_fail_) {
      const auto elapsed =
          std::chrono::steady_clock::now() - last_connect_fail_;
      if (elapsed < std::chrono::seconds(2)) {
        return false;
      }
    }
    std::string err;
    if (!client_.ConnectOrSpawn({}, &err)) {
      has_connect_fail_ = true;
      last_connect_fail_ = std::chrono::steady_clock::now();
      state->session = 0;
      return false;
    }
    has_connect_fail_ = false;
  }
  if (!state->session) {
    std::string err;
    if (!client_.CreateSession(&state->session, &err) || !state->session) {
      state->session = 0;
      return false;
    }
    client_.SetOption(state->session, "ascii_mode", state->ascii_mode, &err);
  }
  return true;
}

void AutoInputEngine::ClearPanel(fcitx::InputContext* ic,
                                 AutoInputState* state) {
  if (state) {
    state->composing = false;
    state->last_cand_count = 0;
    state->last_version = 0;
  }
  if (!ic) return;
  ic->inputPanel().reset();
  ic->updatePreedit();
  ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

void AutoInputEngine::HandleCommitLocked(fcitx::InputContext* ic,
                                           uint64_t session) {
  bool has_commit = false;
  std::string text;
  uint64_t token = 0;
  std::string err;
  if (client_.Commit(session, &has_commit, &text, &token, &err) && has_commit &&
      !text.empty()) {
    if (ic) ic->commitString(text);
    if (token) client_.Confirm(session, token, true, &err);
  }
}

void AutoInputEngine::PublishSnapshotLocked(
    fcitx::InputContext* ic, AutoInputState* state,
    const linux_engine::Utf8Snapshot& snap) {
  if (!ic || !state) return;
  state->composing = snap.is_composing;
  state->last_version = snap.version;
  state->last_cand_count = static_cast<int>(snap.candidates.size());

  auto& panel = ic->inputPanel();
  panel.reset();
  if (!snap.is_composing && snap.candidates.empty()) {
    ic->updatePreedit();
    ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    return;
  }

  fcitx::Text preedit(snap.preedit);
  if (snap.preedit_cursor >= 0 &&
      snap.preedit_cursor <= static_cast<int>(snap.preedit.size())) {
    preedit.setCursor(snap.preedit_cursor);
  }
  if (ic->capabilityFlags().test(fcitx::CapabilityFlag::Preedit)) {
    panel.setClientPreedit(preedit);
  }
  panel.setPreedit(preedit);

  if (!snap.candidates.empty()) {
    panel.setCandidateList(
        std::make_unique<AutoInputCandidateList>(this, snap));
  }
  ic->updatePreedit();
  ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

void AutoInputEngine::keyEvent(const fcitx::InputMethodEntry&,
                               fcitx::KeyEvent& keyEvent) {
  fcitx::InputContext* ic = keyEvent.inputContext();
  if (!ic) return;
  AutoInputState* state = ic->propertyFor(&factory_);
  if (!state) return;

  if (ic->capabilityFlags().testAny(fcitx::CapabilityFlags{
          fcitx::CapabilityFlag::PasswordOrSensitive,
          fcitx::CapabilityFlag::Disable})) {
    state->router.Reset();
    if (state->composing) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (client_.connected() && state->session) {
        std::string err;
        client_.Clear(state->session, &err);
      }
      ClearPanel(ic, state);
    }
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  const bool ready = EnsureSessionLocked(state);
  const UserSettings& prefs = settings_cache_.Get();

  const fcitx::Key key = keyEvent.key();
  const fcitx::KeyStates raw_states = keyEvent.rawKey().states();
  RouteInput in;
  in.keysym = static_cast<uint32_t>(key.sym());
  in.is_release = keyEvent.isRelease();
  in.shift = raw_states.test(fcitx::KeyState::Shift);
  in.ctrl = raw_states.test(fcitx::KeyState::Ctrl);
  in.alt = raw_states.test(fcitx::KeyState::Alt);
  in.super = raw_states.test(fcitx::KeyState::Super);
  in.composing = state->composing;
  in.ascii_mode = state->ascii_mode;
  in.sensitive = false;
  in.engine_ready = ready;
  in.programmer_mode = prefs.programmer_mode;
  in.has_candidates = state->last_cand_count > 0;
  in.candidate_count = state->last_cand_count;

  const RouteDecision dec = state->router.Route(in);
  if (dec.action == RouteAction::kPassThrough) {
    return;
  }

  if (dec.action == RouteAction::kToggleAsciiMode) {
    state->ascii_mode = !state->ascii_mode;
    if (ready && state->session) {
      std::string err;
      if (state->composing) {
        client_.Clear(state->session, &err);
        ClearPanel(ic, state);
      }
      client_.SetOption(state->session, "ascii_mode", state->ascii_mode, &err);
    }
    ic->updateUserInterface(fcitx::UserInterfaceComponent::StatusArea);
    keyEvent.filterAndAccept();
    return;
  }

  if (!ready || !state->session) return;

  std::string err;
  bool consumed = false;
  if (dec.action == RouteAction::kSelectCandidate) {
    bool ok = false;
    if (!client_.Select(state->session, dec.candidate_index, state->last_version,
                        false, &ok, &err)) {
      state->session = 0;
      ClearPanel(ic, state);
      return;
    }
    consumed = ok;
  } else if (dec.action == RouteAction::kToggleSegment) {
    bool toggled = false;
    if (!client_.ToggleSegment(state->session, state->last_version, &toggled,
                               &err)) {
      state->session = 0;
      ClearPanel(ic, state);
      return;
    }
    consumed = toggled;
  } else if (dec.action == RouteAction::kForwardToEngine) {
    if (!client_.ProcessKey(state->session, dec.keysym, dec.rime_modifiers,
                            &consumed, &err)) {
      state->session = 0;
      ClearPanel(ic, state);
      return;
    }
  }

  if (!consumed) {
    return;
  }

  HandleCommitLocked(ic, state->session);
  linux_engine::Utf8Snapshot snap;
  bool sess_ok = false;
  if (!client_.GetContext(state->session, &snap, &sess_ok, &err) || !sess_ok) {
    state->session = 0;
    ClearPanel(ic, state);
    keyEvent.filterAndAccept();
    return;
  }
  PublishSnapshotLocked(ic, state, snap);
  keyEvent.filterAndAccept();
}

void AutoInputEngine::SelectCandidateFromUi(fcitx::InputContext* ic,
                                            int page_index, uint64_t version) {
  if (!ic) return;
  AutoInputState* state = ic->propertyFor(&factory_);
  if (!state) return;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!client_.connected() || !state->session) return;
  std::string err;
  bool ok = false;
  if (!client_.Select(state->session, page_index, version, false, &ok, &err) ||
      !ok) {
    return;
  }
  HandleCommitLocked(ic, state->session);
  linux_engine::Utf8Snapshot snap;
  bool sess_ok = false;
  if (client_.GetContext(state->session, &snap, &sess_ok, &err) && sess_ok) {
    PublishSnapshotLocked(ic, state, snap);
  } else {
    ClearPanel(ic, state);
  }
}

void AutoInputEngine::PageFromUi(fcitx::InputContext* ic, bool next) {
  if (!ic && instance_) ic = instance_->lastFocusedInputContext();
  if (!ic) return;
  AutoInputState* state = ic->propertyFor(&factory_);
  if (!state) return;
  std::lock_guard<std::mutex> lock(mutex_);
  if (!client_.connected() || !state->session) return;
  std::string err;
  bool consumed = false;
  if (!client_.ProcessKey(state->session, next ? 0xff56 : 0xff55, 0, &consumed,
                          &err)) {
    return;
  }
  linux_engine::Utf8Snapshot snap;
  bool sess_ok = false;
  if (client_.GetContext(state->session, &snap, &sess_ok, &err) && sess_ok) {
    PublishSnapshotLocked(ic, state, snap);
  }
}

void AutoInputEngine::activate(const fcitx::InputMethodEntry&,
                               fcitx::InputContextEvent& event) {
  fcitx::InputContext* ic = event.inputContext();
  if (!ic) return;
  AutoInputState* state = ic->propertyFor(&factory_);
  if (!state) return;
  state->router.Reset();
}

void AutoInputEngine::deactivate(const fcitx::InputMethodEntry& entry,
                                 fcitx::InputContextEvent& event) {
  reset(entry, event);
}

void AutoInputEngine::reset(const fcitx::InputMethodEntry&,
                            fcitx::InputContextEvent& event) {
  fcitx::InputContext* ic = event.inputContext();
  if (!ic) return;
  AutoInputState* state = ic->propertyFor(&factory_);
  if (!state) return;
  state->router.Reset();
  std::lock_guard<std::mutex> lock(mutex_);
  if (client_.connected() && state->session) {
    std::string err;
    client_.Clear(state->session, &err);
  }
  ClearPanel(ic, state);
}

std::string AutoInputEngine::subMode(const fcitx::InputMethodEntry&,
                                     fcitx::InputContext& ic) {
  AutoInputState* state = ic.propertyFor(&factory_);
  return (state && state->ascii_mode) ? "英文" : "中文";
}

std::string AutoInputEngine::subModeLabelImpl(const fcitx::InputMethodEntry&,
                                              fcitx::InputContext& ic) {
  AutoInputState* state = ic.propertyFor(&factory_);
  return (state && state->ascii_mode) ? "英" : "中";
}

std::string AutoInputEngine::subModeIconImpl(const fcitx::InputMethodEntry&,
                                             fcitx::InputContext&) {
  return "fcitx-rime";
}

}  // namespace linux_fcitx5
}  // namespace autoime

FCITX_ADDON_FACTORY_V2_BACKWARDS(autoinput,
                                 autoime::linux_fcitx5::AutoInputEngineFactory);
