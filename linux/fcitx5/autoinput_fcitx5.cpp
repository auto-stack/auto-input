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
                         const linux_engine::Utf8Snapshot& snap,
                         const std::vector<std::string>* override_texts = nullptr,
                         const std::string* suggestion_text = nullptr,
                         const std::string& suggestion_tag = "建议")
      : engine_(engine),
        has_prev_(snap.page_no > 0),
        has_next_(!snap.is_last_page),
        page_no_(snap.page_no) {
    setPageable(this);
    std::vector<std::string> texts;
    if (override_texts) {
      texts = *override_texts;
      has_prev_ = false;
      has_next_ = false;
      page_no_ = 0;
    } else {
      texts = snap.candidates;
    }
    cursor_ = (snap.highlighted >= 0 && snap.highlighted < static_cast<int>(texts.size()))
                  ? snap.highlighted : 0;
    const size_t base_n = texts.size();
    if (suggestion_text) texts.push_back(*suggestion_text);
    labels_.reserve(texts.size());
    words_.reserve(texts.size());
    for (size_t i = 0; i < texts.size(); ++i) {
      std::string lbl;
      fcitx::Text cmt;
      if (suggestion_text && i == base_n) {
        lbl = "F6. ";
        cmt = fcitx::Text(suggestion_tag);
      } else if (override_texts) {
        lbl = std::to_string(i + 1) + ". ";
      } else {
        lbl = i < snap.labels.size() ? snap.labels[i] : std::to_string(i + 1);
        lbl += ". ";
        if (i < snap.comments.size()) cmt = fcitx::Text(snap.comments[i]);
      }
      labels_.emplace_back(lbl);
      words_.push_back(std::make_unique<AutoInputCandidateWord>(
          engine_, static_cast<int>(i), snap.version, fcitx::Text(texts[i]), std::move(cmt)));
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
  const char* ne = std::getenv("AUTOIME_NEURAL_ENABLE");
  neural_enabled_ = ne && std::string(ne) == "1";
  client_.SetEngineExe(ResolveEngineBin());
  if (instance_) {
    neural_timer_ = instance_->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, 80000, 0,
        [this](fcitx::EventSourceTime*, uint64_t) {
          PollNeuralTimer();
          return true;
        });
  }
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
      .setIcon("autoinput-zh")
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
    InvalidateNeuralStateLocked(state);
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
    if (neural_enabled_) {
      bool ctx_ok = false;
      if (client_.NeuralContext(session, 0, text, &ctx_ok, &err) && ctx_ok) {
        if (ic) {
          AutoInputState* st_ptr = ic->propertyFor(&factory_);
          if (st_ptr) ++st_ptr->neural_context_epoch;
        }
      }
    }
  }
}

void AutoInputEngine::PublishSnapshotLocked(
    fcitx::InputContext* ic, AutoInputState* state,
    const linux_engine::Utf8Snapshot& snap) {
  if (!ic || !state) return;
  state->composing = snap.is_composing;
  state->last_version = snap.version;

  auto& panel = ic->inputPanel();
  panel.reset();
  if (!snap.is_composing && snap.candidates.empty()) {
    state->last_cand_count = 0;
    state->native_display_count = 0;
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

  std::vector<std::string> view_texts;
  const std::vector<std::string>* override_ptr = nullptr;
  std::string sug_text;
  const std::string* sug_ptr = nullptr;
  if (state->neural_view.active()) {
    if (state->neural_view.MapSlot(0, snap.version, state->focus_generation)) {
      for (const auto& vi : state->neural_view.items())
        if (view_texts.size() < snap.candidates.size()) view_texts.push_back(vi.id.text);
      override_ptr = &view_texts;
    } else {
      state->neural_view.Invalidate();
    }
  }
  state->native_display_count = override_ptr ? view_texts.size() : snap.candidates.size();
  state->last_cand_count = static_cast<int>(state->native_display_count);
  if (state->neural_has_sug && state->neural_sug_item.id.version == snap.version) {
    sug_text = state->neural_sug_item.id.text;
    sug_ptr = &sug_text;
  }

  if (!snap.candidates.empty()) {
    panel.setCandidateList(std::make_unique<AutoInputCandidateList>(
        this, snap, override_ptr, sug_ptr,
        state->neural_sug_prediction ? "预测" : "建议"));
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
        if (neural_enabled_) ClearNeuralContextLocked(state->session, state);
      }
      InvalidateNeuralStateLocked(state);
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

  if (neural_enabled_ && !keyEvent.isRelease() && key.sym() == 0xffc3 &&
      !raw_states.test(fcitx::KeyState::Shift) && !raw_states.test(fcitx::KeyState::Ctrl) &&
      !raw_states.test(fcitx::KeyState::Alt) && !raw_states.test(fcitx::KeyState::Super)) {
    if (state->neural_has_sug && ready && state->session) {
      SelectNeuralSuggestionLocked(ic, state);
      keyEvent.filterAndAccept();
      return;
    }
  }
  const RouteDecision dec = state->router.Route(in);
  if (dec.action == RouteAction::kPassThrough) {
    if (!keyEvent.isRelease()) InvalidateNeuralStateLocked(state);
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
  bool neural_handled = false;

  if (dec.action == RouteAction::kSelectCandidate) {
    if (neural_enabled_ && (state->neural_view.active() || state->neural_has_sug) &&
        dec.candidate_index == static_cast<int>(state->native_display_count) &&
        state->neural_has_sug) {
      SelectNeuralSuggestionLocked(ic, state);
      keyEvent.filterAndAccept();
      return;
    }
    if (neural_enabled_ && state->neural_view.active()) {
      const auto* vi = state->neural_view.MapSlot(
          static_cast<size_t>(dec.candidate_index), state->last_version,
          state->focus_generation);
      if (vi && !vi->is_prediction) {
        const auto ident = vi->id;
        (void)SelectNeuralIdentityLocked(ic, state, ident);
        keyEvent.filterAndAccept();
        return;
      }
      InvalidateNeuralStateLocked(state);
      keyEvent.filterAndAccept();
      return;
    }
    bool ok = false;
    if (!client_.Select(state->session, dec.candidate_index, state->last_version,
                        false, &ok, &err)) {
      state->session = 0;
      ClearPanel(ic, state);
      return;
    }
    consumed = ok;
  } else if (dec.action == RouteAction::kToggleSegment) {
    InvalidateNeuralStateLocked(state);
    bool toggled = false;
    if (!client_.ToggleSegment(state->session, state->last_version, &toggled,
                               &err)) {
      state->session = 0;
      ClearPanel(ic, state);
      return;
    }
    consumed = toggled;
  } else if (dec.action == RouteAction::kForwardToEngine) {
    if (neural_enabled_ && state->neural_view.active() &&
        dec.keysym == 0x20 && dec.rime_modifiers == 0) {
      const size_t hi = static_cast<size_t>(state->neural_view.highlight() < 0 ? 0 : state->neural_view.highlight());
      if (state->neural_has_sug && hi >= state->neural_view.items().size()) {
        SelectNeuralSuggestionLocked(ic, state);
        keyEvent.filterAndAccept();
        return;
      }
      const auto* vi = state->neural_view.MapSlot(hi, state->last_version, state->focus_generation);
      if (vi && !vi->is_prediction) {
        const auto ident = vi->id;
        (void)SelectNeuralIdentityLocked(ic, state, ident);
        keyEvent.filterAndAccept();
        return;
      }
      InvalidateNeuralStateLocked(state);
      keyEvent.filterAndAccept();
      return;
    }
    InvalidateNeuralStateLocked(state);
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

  (void)neural_handled;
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
  if (state->neural_has_sug && page_index == static_cast<int>(state->native_display_count) &&
      version == state->last_version) {
    SelectNeuralSuggestionLocked(ic, state);
    return;
  }
  if (state->neural_view.active()) {
    const auto* vi = (page_index >= 0) ? state->neural_view.MapSlot(
        static_cast<size_t>(page_index), version, state->focus_generation) : nullptr;
    if (vi && !vi->is_prediction) {
      const auto ident = vi->id;
      SelectNeuralIdentityLocked(ic, state, ident);
      return;
    }
    InvalidateNeuralStateLocked(state);
    linux_engine::Utf8Snapshot snap0;
    bool sess_ok0 = false;
    if (client_.GetContext(state->session, &snap0, &sess_ok0, &err) && sess_ok0)
      PublishSnapshotLocked(ic, state, snap0);
    return;
  }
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
  InvalidateNeuralStateLocked(state);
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
  ++state->focus_generation;
  std::lock_guard<std::mutex> lock(mutex_);
  if (neural_enabled_ && client_.connected() && state->session)
    ClearNeuralContextLocked(state->session, state);
  else InvalidateNeuralStateLocked(state);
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
  ++state->focus_generation;
  if (client_.connected() && state->session) {
    std::string err;
    client_.Clear(state->session, &err);
    if (neural_enabled_) ClearNeuralContextLocked(state->session, state);
  }
  InvalidateNeuralStateLocked(state);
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
                                             fcitx::InputContext& ic) {
  AutoInputState* state = ic.propertyFor(&factory_);
  return (state && state->ascii_mode) ? "autoinput-en" : "autoinput-zh";
}


void AutoInputEngine::InvalidateNeuralStateLocked(AutoInputState* state) {
  if (!state) return;
  state->neural_view.Invalidate();
  state->neural_has_sug = false;
  state->neural_sug_prediction = false;
  state->neural_job_id = 0;
  state->neural_req_version = 0;
  ++state->neural_input_epoch;
}

void AutoInputEngine::ClearNeuralContextLocked(uint64_t session,
                                               AutoInputState* state) {
  InvalidateNeuralStateLocked(state);
  if (!state) return;
  ++state->neural_context_epoch;
  if (client_.connected() && session) {
    std::string err;
    bool ok = false;
    client_.NeuralContext(session, 1, "", &ok, &err);
  }
}

bool AutoInputEngine::SelectNeuralIdentityLocked(
    fcitx::InputContext* ic, AutoInputState* state,
    const autoime::NativeCandidateIdentity& id) {
  if (!state || !client_.connected() || !state->session) return false;
  std::string err;
  autoime::NeuralSelectStatus st = autoime::NeuralSelectStatus::kUnavailable;
  const bool ok = client_.NeuralSelect(state->session, 1, id, &st, &err) &&
                  st == autoime::NeuralSelectStatus::kSelected;
  InvalidateNeuralStateLocked(state);
  if (ok) {
    HandleCommitLocked(ic, state->session);
  }
  linux_engine::Utf8Snapshot snap;
  bool sess_ok = false;
  if (client_.GetContext(state->session, &snap, &sess_ok, &err) && sess_ok) {
    PublishSnapshotLocked(ic, state, snap);
  } else {
    ClearPanel(ic, state);
  }
  return ok;
}

bool AutoInputEngine::SelectNeuralSuggestionLocked(fcitx::InputContext* ic,
                                                   AutoInputState* state) {
  if (!state || !state->neural_has_sug || !ic) return false;
  const auto sug = state->neural_sug_item;
  const bool is_pred = state->neural_sug_prediction;
  const uint64_t ver = state->last_version;
  if (!sug.id.version || sug.id.version != ver) {
    InvalidateNeuralStateLocked(state);
    return false;
  }
  if (is_pred) {
    // Explicit prediction adoption: commit text once directly, never SelectCandidate,
    // never Confirm learn. Clear engine composition and append only memory context.
    InvalidateNeuralStateLocked(state);
    ic->commitString(sug.id.text);
    std::string err;
    client_.Clear(state->session, &err);
    bool ctx_ok = false;
    client_.NeuralContext(state->session, 0, sug.id.text, &ctx_ok, &err);
    ++state->neural_context_epoch;
    linux_engine::Utf8Snapshot snap;
    bool sess_ok = false;
    if (client_.GetContext(state->session, &snap, &sess_ok, &err) && sess_ok)
      PublishSnapshotLocked(ic, state, snap);
    else
      ClearPanel(ic, state);
    return true;
  }
  return SelectNeuralIdentityLocked(ic, state, sug.id);
}

void AutoInputEngine::PollNeuralTimer() {
  if (!neural_enabled_ || !instance_ || !client_.connected()) return;
  std::lock_guard<std::mutex> lock(mutex_);
  fcitx::InputContext* ic = instance_->lastFocusedInputContext();
  if (!ic) return;
  AutoInputState* state = ic->propertyFor(&factory_);
  if (!state || !state->session || !state->composing || !state->neural_supported)
    return;
  if (ic->capabilityFlags().testAny(fcitx::CapabilityFlags{
          fcitx::CapabilityFlag::PasswordOrSensitive,
          fcitx::CapabilityFlag::Disable})) {
    ClearNeuralContextLocked(state->session, state);
    return;
  }
  std::string err;
  linux_engine::Utf8Snapshot snap;
  bool sess_ok = false;
  if (!client_.GetContext(state->session, &snap, &sess_ok, &err) || !sess_ok) return;
  if (snap.version != state->last_version)
    InvalidateNeuralStateLocked(state);
  const uint64_t cur_version = snap.version;

  if (state->neural_job_id != 0) {
    autoime::NeuralJobResult jr;
    if (!client_.NeuralRerankPoll(state->session, state->neural_job_id,
                                  state->neural_req_version, &jr, &err)) {
      InvalidateNeuralStateLocked(state);
      PublishSnapshotLocked(ic, state, snap);
      return;
    }
    if (jr.status == autoime::NeuralRerankStatus::kPending) return;
    state->neural_job_id = 0;
    bool changed = false;
    if (jr.status == autoime::NeuralRerankStatus::kReady) {
      std::vector<autoime::NeuralViewItem> vitems;
      for (const auto& vc : jr.view) {
        autoime::NeuralViewItem vi;
        vi.id = vc.id;
        vi.id.version = state->neural_req_version;
        vitems.push_back(vi);
      }
      const auto r = state->neural_view.Complete(
          state->neural_request_id, state->neural_req_version, state->neural_context_epoch,
          cur_version, state->focus_generation, state->neural_input_epoch,
          snap.page_no, snap.highlighted, vitems, nullptr, false);
      changed = r == autoime::ViewApplyResult::kAppliedView;
      if (changed) {
        state->neural_view.ClearSuggestionSlot();
        state->neural_has_sug = false;
        state->neural_sug_prediction = false;
      }
    } else if (jr.status == autoime::NeuralRerankStatus::kSuggestionOnly &&
               jr.has_suggestion) {
      autoime::NeuralViewItem s;
      s.id = jr.suggestion.id;
      s.id.version = state->neural_req_version;
      s.is_prediction = jr.suggestion.is_prediction;
      state->neural_view.SetSuggestionSlot(s, cur_version);
      state->neural_sug_item = s;
      state->neural_has_sug = true;
      state->neural_sug_prediction = s.is_prediction;
      changed = true;
    } else {
      changed = state->neural_view.active() || state->neural_has_sug;
      InvalidateNeuralStateLocked(state);
    }
    if (changed) PublishSnapshotLocked(ic, state, snap);
    return;
  }

  if (!state->neural_view.active() && !state->neural_has_sug &&
      snap.version != state->neural_last_attempt_version && snap.is_composing &&
      !snap.segment_local && snap.segment_prefix_end == 0) {
    state->neural_last_attempt_version = snap.version;
    state->neural_req_version = snap.version;
    state->neural_request_id = ++state->neural_client_token;
    state->neural_view.BeginRequest(state->neural_request_id, snap.version,
                                    state->focus_generation, state->neural_input_epoch,
                                    state->neural_context_epoch, snap.page_no, snap.highlighted);
    autoime::NeuralRerankStatus st = autoime::NeuralRerankStatus::kDisabled;
    uint64_t jid = 0;
    if (!client_.NeuralRerankRequest(state->session, snap.version,
                                     state->neural_request_id, &st, &jid, &err)) {
      state->neural_view.Invalidate();
      return;
    }
    if (st == autoime::NeuralRerankStatus::kUnsupported) {
      state->neural_supported = false;
      state->neural_view.Invalidate();
      return;
    }
    if (st == autoime::NeuralRerankStatus::kPending && jid != 0) state->neural_job_id = jid;
    else state->neural_view.Invalidate();
  }
}

}  // namespace linux_fcitx5
}  // namespace autoime

FCITX_ADDON_FACTORY_V2_BACKWARDS(autoinput,
                                 autoime::linux_fcitx5::AutoInputEngineFactory);
