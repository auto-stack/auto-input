#include <initguid.h>
#include "../ime.h"

#include <cstdio>
#include <inputscope.h>
#include <utility>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

void AutoIMEAddRefObject() {}
void AutoIMEReleaseObject() {}

namespace {

class OwnerScope final : public ITfReadOnlyProperty, public ITfInputScope {
 public:
  HRESULT value_result = S_OK;
  VARTYPE type = VT_EMPTY;
  InputScope kind = IS_DEFAULT;
  HRESULT scopes_result = S_OK;
  bool wrong_length = false;
  ITfRange* expected_range = nullptr;

  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_ITfInputScope) *out = static_cast<ITfInputScope*>(this);
    else if (id == IID_IUnknown || id == IID_ITfReadOnlyProperty)
      *out = static_cast<ITfReadOnlyProperty*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override { return --refs_; }
  STDMETHODIMP GetValue(TfEditCookie cookie, ITfRange* range, VARIANT* value) override {
    if (cookie != 17 || range != expected_range) return TF_E_NOLOCK;
    VariantInit(value);
    if (value_result != S_OK) return value_result;
    value->vt = type;
    if (type == VT_UNKNOWN) {
      value->punkVal = static_cast<ITfInputScope*>(this);
      AddRef();
    }
    return S_OK;
  }
  STDMETHODIMP GetInputScopes(InputScope** scopes, UINT* count) override {
    *scopes = nullptr;
    *count = 0;
    if (scopes_result != S_OK) return scopes_result;
    *count = 1;
    if (wrong_length) return S_OK;
    *scopes = static_cast<InputScope*>(CoTaskMemAlloc(sizeof(InputScope)));
    if (!*scopes) return E_OUTOFMEMORY;
    **scopes = kind;
    return S_OK;
  }
  STDMETHODIMP GetType(GUID*) override { return E_NOTIMPL; }
  STDMETHODIMP EnumRanges(TfEditCookie, IEnumTfRanges**, ITfRange*) override { return E_NOTIMPL; }
  STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
  STDMETHODIMP GetPhrase(BSTR**, UINT*) override { return E_NOTIMPL; }
  STDMETHODIMP GetRegularExpression(BSTR*) override { return E_NOTIMPL; }
  STDMETHODIMP GetSRGS(BSTR*) override { return E_NOTIMPL; }
  STDMETHODIMP GetXML(BSTR*) override { return E_NOTIMPL; }

 private:
  ULONG refs_ = 1;
};

class EditHost final : public ITfContext, public ITfComposition, public ITfRange {
 public:
  explicit EditHost(bool asynchronous, bool reject_request, bool reject_write)
      : asynchronous_(asynchronous), reject_request_(reject_request),
        reject_write_(reject_write) {}

  std::wstring text = L"是 de";
  int writes = 0;
  bool reject_selection = false;
  bool selection_empty = true;
  HRESULT empty_result = S_OK;
  DWORD status_flags = 0;
  int completed = 0;
  ComPtr<ITfEditSession> callback;

  STDMETHODIMP QueryInterface(REFIID, void** out) override {
    *out = nullptr;
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
  STDMETHODIMP_(ULONG) Release() override { return --references_; }
  STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* edit, DWORD flags,
                                  HRESULT* result) override {
    if (std::exchange(reject_request_, false)) return E_ACCESSDENIED;
    if (std::exchange(asynchronous_, false) && (flags & TF_ES_SYNC)) {
      *result = TF_E_SYNCHRONOUS;
    } else if (flags & TF_ES_ASYNC) {
      callback = edit;
      *result = TF_S_ASYNC;
    } else {
      *result = edit->DoEditSession(17);
    }
    return S_OK;
  }
  STDMETHODIMP GetRange(ITfRange** out) override {
    AddRef();
    *out = static_cast<ITfRange*>(this);
    return S_OK;
  }
  STDMETHODIMP SetText(TfEditCookie cookie, DWORD, const WCHAR* value, LONG length) override {
    if (cookie != 17 || std::exchange(reject_write_, false)) return E_ACCESSDENIED;
    text.assign(value, length);
    ++writes;
    return S_OK;
  }
  STDMETHODIMP EndComposition(TfEditCookie) override { ++completed; return S_OK; }
  STDMETHODIMP SetSelection(TfEditCookie, ULONG, const TF_SELECTION*) override { return S_OK; }
  STDMETHODIMP Collapse(TfEditCookie, TfAnchor) override { return S_OK; }

  STDMETHODIMP InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP GetSelection(TfEditCookie cookie, ULONG, ULONG, TF_SELECTION* selection,
                            ULONG* fetched) override {
    if (reject_selection) return E_ACCESSDENIED;
    if (cookie != 17 || !selection || !fetched) return E_INVALIDARG;
    selection[0] = {};
    if (FAILED(GetRange(&selection[0].range))) return E_FAIL;
    *fetched = 1;
    return S_OK;
  }
  STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
  STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
  STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
  STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
  STDMETHODIMP GetStatus(TF_STATUS* status) override {
    *status = {};
    status->dwStaticFlags = status_flags;
    return S_OK;
  }
  STDMETHODIMP GetProperty(REFGUID, ITfProperty**) override { return E_FAIL; }
  STDMETHODIMP GetAppProperty(REFGUID id, ITfReadOnlyProperty** out) override {
    *out = nullptr;
    if (id != GUID_PROP_INPUTSCOPE) return E_INVALIDARG;
    if (scope_request == S_OK && owner_scope) {
      *out = owner_scope;
      owner_scope->AddRef();
    }
    return scope_request;
  }
  OwnerScope* owner_scope = nullptr;
  HRESULT scope_request = S_FALSE;
  STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
  STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
  STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
  STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
  STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG*) override { return E_NOTIMPL; }
  STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
  STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
  STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftStart(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftEnd(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP IsEmpty(TfEditCookie, BOOL* out) override {
    *out = selection_empty;
    return empty_result;
  }
  STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
  STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
  STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
  STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
  STDMETHODIMP Clone(ITfRange**) override { return E_NOTIMPL; }
  STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }

 private:
  ULONG references_ = 1;
  bool asynchronous_;
  bool reject_request_;
  bool reject_write_;
};

}  // namespace

// Replay non-key actions at the service boundary. Seed a genuine verified
// token and a queued space so missing invalidation would produce an observation.
bool TestVocabularyRejection(const std::string& operation) {
  ComPtr<CTextService> service;
  service.Attach(new CTextService);
  EditHost host(false, false, false);
  OwnerScope scope;
  scope.expected_range = &host;
  scope.type = VT_UNKNOWN;
  host.scope_request = S_OK;
  host.owner_scope = &scope;
  if (!service->VocabularyFieldSafe(&host)) return false;
  if (operation == "password" || operation == "pin_inputscope" ||
      operation == "selection_query_failure" || operation == "readonly") {
    int sends = 0;
    const auto send = [&] { ++sends; return true; };
    if (!service->SendEnglishQuery(&host, true, true, send) || sends != 1 ||
        service->SendEnglishQuery(&host, true, false, send)) return false;
    host.selection_empty = false;
    if (service->SendEnglishQuery(&host, true, true, send)) return false;
    host.selection_empty = true;
    host.empty_result = E_FAIL;
    if (service->SendEnglishQuery(&host, true, true, send)) return false;
    host.empty_result = S_OK;
    if (operation == "password") scope.kind = IS_PASSWORD;
    if (operation == "pin_inputscope") scope.kind = IS_NUMERIC_PIN;
    if (operation == "selection_query_failure") host.reject_selection = true;
    if (operation == "readonly") host.status_flags = TF_SD_READONLY;
    if (service->SendEnglishQuery(&host, true, true, send) || sends != 1 ||
        service->VocabularyFieldSafe(&host) || host.writes != 0) return false;
    scope.kind = IS_DEFAULT;
    host.reject_selection = false;
    host.status_flags = 0;
    return service->SendEnglishQuery(&host, true, true, send) && sends == 2;
  }

  VocabularyWordWindow w;
  w.at_document_start = w.right_known = w.anchor_valid = true;
  w.left = L"auto-lang";
  std::vector<std::string> words;
  auto& state = service->vocabulary_state_;
  if (operation == "paste" || operation == "autofill") {
    // Non-key text changes do not supply any physical key codes. The next
    // real space must not retroactively attribute the inserted spelling.
    if (state.ApplyObservedBatch(w, {}, &words) || !words.empty()) return false;
  } else {
    if (!state.ApplyObservedBatch(w, {'a','u','t','o','-','l','a','n','g'},
                                  &words) || !state.active()) return false;
    service->vocabulary_queued_keys_ = {' '};
    if (operation == "voice") service->VoiceAction(nullptr);
    else if (operation == "ai_insert") service->OpenAi(nullptr);
    else if (operation == "select_our_candidate") {
      // The same cancellation runs at the successful selection boundary.
      service->CancelVocabularyLearning();
    } else return false;
    if (state.active() || !service->vocabulary_queued_keys_.empty() ||
        !service->vocabulary_observe_pending_.empty()) return false;
  }
  w.left += L' ';
  state.ApplyObservedBatch(w, {' '}, &words);
  return words.empty() && state.observed_word().empty() && !state.active();
}

bool TestSegmentTsfCommit(const std::string& resources, const std::string& profile) {
  {
    EditHost host(false, false, false);
    const auto check = [&](TfEditCookie cookie, bool expected, const char* label) {
      if (CTextService::SymbolScopeAllowed(&host, cookie, &host) == expected) return true;
      std::printf("FAIL symbol scope %s\n", label);
      return false;
    };
    if (!check(17, true, "unsupported owner property")) return false;
    host.scope_request = E_FAIL;
    if (!check(17, false, "owner unavailable")) return false;
    host.scope_request = S_OK;
    if (!check(17, false, "missing property object")) return false;
    OwnerScope scope;
    scope.expected_range = &host;
    host.owner_scope = &scope;
    if (!check(17, true, "CUAS ordinary empty owner scope") ||
        !check(16, false, "wrong edit cookie")) return false;
    scope.value_result = S_FALSE;
    if (!check(17, false, "ambiguous value")) return false;
    scope.value_result = S_OK;
    scope.type = VT_I4;
    if (!check(17, false, "wrong type")) return false;
    scope.type = VT_UNKNOWN;
    if (!check(17, true, "ordinary explicit scope")) return false;
    for (auto kind : {IS_PASSWORD, IS_NUMERIC_PASSWORD, IS_NUMERIC_PIN,
                      IS_ALPHANUMERIC_PIN, IS_ALPHANUMERIC_PIN_SET}) {
      scope.kind = kind;
      if (!check(17, false, "owner password or PIN")) return false;
    }
    scope.kind = IS_DEFAULT;
    scope.scopes_result = E_FAIL;
    if (!check(17, false, "scope read failure")) return false;
    scope.scopes_result = S_OK;
    scope.wrong_length = true;
    if (!check(17, false, "malformed scope list")) return false;
  }
  ComPtr<CTextService> service;
  service.Attach(new CTextService);
  RimeEngine& engine = service->engine_;
  struct ShutDownEngine {
    RimeEngine& engine;
    ~ShutDownEngine() { engine.Shutdown(); }
  } shutdown{engine};
  engine.SetPaths(resources, profile);
  std::string error;
  if (!engine.EnsureReady(&error)) return false;
  const auto session = engine.CreateSession();
  if (!session || !engine.SetOption(session, "simplification", true)) return false;
  service->rime_session_ = session;

  // PLAN-029 final review F-02: strict query/observation field proof. Missing
  // ordinary app scope is allowed, but an app-only password/PIN scope or a
  // failed/ambiguous scope read must reject in the same helper used by
  // CanOfferEnglish when learning is enabled.
  {
    EditHost host(false, false, false);
    if (!service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: ordinary absent scope rejected\n");
      return false;
    }
    host.scope_request = E_ACCESSDENIED;
    if (service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: property read failure accepted\n");
      return false;
    }
    host.scope_request = S_OK;
    OwnerScope scope;
    scope.expected_range = &host;
    scope.type = VT_UNKNOWN;
    scope.kind = IS_PASSWORD;
    host.owner_scope = &scope;
    if (service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: app-only password accepted\n");
      return false;
    }
    scope.kind = IS_NUMERIC_PIN;
    if (service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: app-only PIN accepted\n");
      return false;
    }
    scope.kind = IS_DEFAULT;
    if (!service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: ordinary explicit scope rejected\n");
      return false;
    }
    scope.value_result = E_ACCESSDENIED;
    if (service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: value read failure accepted\n");
      return false;
    }
    scope.value_result = S_OK;
    scope.type = VT_I4;
    if (service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: malformed scope value accepted\n");
      return false;
    }
    scope.type = VT_UNKNOWN;
    scope.scopes_result = E_FAIL;
    if (service->LearningScopeSafe(&host)) {
      std::printf("FAIL strict scope: scope list failure accepted\n");
      return false;
    }
  }

  enum class Result { kRequestRejected, kWriteRejected, kStale, kAsync, kSync };
  for (const auto outcome : {Result::kRequestRejected, Result::kWriteRejected,
                            Result::kStale, Result::kAsync, Result::kSync}) {
    const bool asynchronous = outcome == Result::kStale || outcome == Result::kAsync;
    const bool success = outcome == Result::kAsync || outcome == Result::kSync;
    engine.ClearComposition(session);
    for (const unsigned char key : std::string("shide"))
      if (!engine.ProcessKey(session, key, 0)) return false;
    if (!engine.ToggleSegment(session) || !engine.ProcessKey(session, ' ', 0) ||
        !engine.ProcessKey(session, ' ', 0)) return false;
    bool has = false;
    uint64_t token = 0;
    const auto word = engine.TakeCommit(session, &has, nullptr, &token);
    if (!has || token == 0 || word != "是的") return false;

    EditHost host(asynchronous, outcome == Result::kRequestRejected,
                  outcome == Result::kWriteRejected);
    service->active_ctx_ = &host;
    service->composition_ = &host;
    host.AddRef();
    host.AddRef();
    service->origin_.text = L"原选区";
    const int before = engine.LearnedCommitCount(session, "shi de", "是的");
    service->ApplyCompositionState(&host, true, word, {}, token);
    if (asynchronous) {
      if (!host.callback || engine.LearnedCommitCount(session, "shi de", "是的") != before ||
          host.writes != 0) return false;
      if (outcome == Result::kStale) service->OnSetFocus(FALSE);
      const HRESULT edit = host.callback->DoEditSession(17);
      if (edit != (success ? S_OK : E_ABORT) || host.callback->DoEditSession(17) != E_ABORT)
        return false;
      host.callback.Reset();
    }
    const int expected = success ? (before < 0 ? 1 : before + 1) : before;
    if (host.completed != 1 || host.writes != 1 || service->pending_segment_token_ ||
        host.text != (success ? L"是的" : L"原选区") ||
        engine.LearnedCommitCount(session, "shi de", "是的") != expected) {
      std::printf("FAIL segment TSF outcome=%d\n", static_cast<int>(outcome));
      return false;
    }
  }
  // Exercise the production TSF key sink against the real segmented page.
  EditHost shortcuts(false, false, false);
  auto test_key = [&](WPARAM vk, bool expected) {
    BOOL eaten = FALSE;
    return service->OnTestKeyDown(&shortcuts, vk, 0, &eaten) == S_OK &&
           (eaten != FALSE) == expected;
  };
  auto press_key = [&](WPARAM vk, bool repeat) {
    BOOL eaten = FALSE;
    return service->OnKeyDown(&shortcuts, vk, repeat ? (1L << 30) : 0, &eaten) == S_OK &&
           eaten != FALSE;
  };
  if (!test_key(VK_F1, false) || !test_key(VK_F2, false) || !test_key(VK_F3, false)) return false;
  engine.ClearComposition(session);
  for (const unsigned char key : std::string("shide"))
    if (!engine.ProcessKey(session, key, 0)) return false;
  RimeEngine::Snapshot page;
  if (!engine.GetContext(session, &page) || !page.segment_available || page.segment_local)
    return false;
  g_hInst = GetModuleHandleW(nullptr);
  const RECT caret{70, 70, 72, 90};
  auto& window = service->candidate_wnd_;
  window.SetEmojiHandler([](uint64_t) {});
  if (!window.EnsureCreated(nullptr)) return false;
  window.Show(page, caret);
  service->active_ctx_ = &shortcuts;
  service->composition_ = &shortcuts;
  shortcuts.AddRef();
  shortcuts.AddRef();
  service->candidate_version_ = page.version;
  service->candidate_generation_ = service->generation_;
  service->origin_.text = L"原选区";
  auto segment_local = [&] {
    RimeEngine::Snapshot current;
    return engine.GetContext(session, &current) && current.segment_local;
  };
  bool ok = test_key(VK_F2, true) && !segment_local() &&
            press_key(VK_F2, false) && segment_local() &&
            press_key(VK_F2, true) && segment_local();
  ok = ok && window.OpenEmoji(nullptr, caret, {});
  if (window.emoji().visible()) {
    service->emoji_context_ = &shortcuts;
    shortcuts.AddRef();
    service->emoji_owner_ = GetFocus();
    service->emoji_generation_ = service->generation_;
    ok = ok && test_key(VK_F2, false) && segment_local() &&
         test_key(VK_F3, true) && window.emoji().visible() &&
         press_key(VK_F3, true) && window.emoji().visible() &&
         window.OpenSymbol(nullptr, caret) && window.symbol().visible() && !window.emoji().visible() &&
         press_key(VK_F5, false) && !window.symbol().visible() &&
         window.visible() && segment_local();
  }
  // Simulated capture uses the real keyboard sink. Probe and auto-repeat
  // cannot stop recording, and Escape must restore the exact candidate page.
  const int writes_before_voice = shortcuts.writes;
  const auto before_voice = shortcuts.text;
  if (ok && window.OpenPanel(PanelKind::Voice, nullptr, caret)) {
    service->emoji_context_ = &shortcuts;
    shortcuts.AddRef();
    service->emoji_owner_ = GetFocus();
    service->emoji_generation_ = service->generation_;
    using State = autoime::VoicePanel::State;
    ok = test_key(VK_F1, true) && press_key(VK_F1, true) &&
         window.voice().state() == State::Starting &&
         press_key(VK_F1, false) && window.voice().state() == State::Decoding &&
         press_key(VK_ESCAPE, false) && !window.voice().visible() &&
         window.visible() && segment_local() && shortcuts.writes == writes_before_voice &&
         shortcuts.text == before_voice;
  } else ok = false;
  ok = ok && window.OpenPanel(PanelKind::Voice, nullptr, caret);
  service->OnSetFocus(FALSE);
  // Focus loss restores the original selection, which is itself a TSF write.
  ok = ok && !window.voice().visible() && shortcuts.text == L"原选区";
  if (!ok) {
    std::printf("FAIL candidate key scope or mode transition\n");
    return false;
  }
  // Idle bare F5 must pass through to the host when no candidate page or panel is open.
  BOOL eaten = TRUE;
  ok = service->OnTestKeyDown(&shortcuts, VK_F5, 0, &eaten) == S_OK && !eaten;
  eaten = TRUE;
  ok = ok && service->OnKeyDown(&shortcuts, VK_F5, 0, &eaten) == S_OK && !eaten;
  if (!ok) std::printf("FAIL idle bare F5 pass-through\n");
  engine.DestroySession(session);
  service->rime_session_ = 0;
  return ok;
}
