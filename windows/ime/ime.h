// AutoIME Windows x64 - TSF text service (PLAN-069 T-02/T-03, PLAN-070 T-01).
// Minimal x64 TSF keyboard TIP: registers with its own CLSID and language
// profile, routes keys through a deduplicating router, and applies the Rime
// composition/commit result to the host's edit context.
#ifndef AUTOIME_IME_H_
#define AUTOIME_IME_H_

#include <windows.h>
#include <msctf.h>

#include "candidate_window.h"
#include "lang_bar_item.h"
#include "key_router.h"
#include "rime_engine.h"
#include "vocabulary_learning.h"
#include "../../core/neural_job.h"
#include "user_settings.h"

#include <bitset>
#include <functional>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using autoime::VocabularyWindowHasToken;
using autoime::VocabularyWordWindow;

// {02e1e367-4389-429e-b13c-483eb5555d37}
DEFINE_GUID(CLSID_AutoIMETextService,
            0x02e1e367, 0x4389, 0x429e, 0xb1, 0x3c, 0x48, 0x3e, 0xb5, 0x55,
            0x5d, 0x37);
// AutoIME language profile (zh-CN 0x0804) {e8713320-7ae4-40d8-9850-af2ea17afd00}
DEFINE_GUID(GUID_PROFILE_AUTOIME,
            0xe8713320, 0x7ae4, 0x40d8, 0x98, 0x50, 0xaf, 0x2e, 0xa1, 0x7a,
            0xfd, 0x00);

constexpr LANGID kAutoIMElangid = 0x0804;  // Chinese (Simplified)

// Append a structural line to %TEMP%\autoime-ime.log (best effort, never
// fatal). This entry point is for identity/paths/rectangles/HRESULTs only;
// key codes, pre-edit, selection and committed text must never be passed here.
void ImeLog(const char* fmt, ...);

// COM object count shared by DllCanUnloadNow (dllmain.cpp).
void AutoIMEAddRefObject();
void AutoIMEReleaseObject();
void AutoIMELockServer(BOOL fLock);

extern HINSTANCE g_hInst;

class CClassFactory final : public IClassFactory {
 public:
  CClassFactory() : ref_(1) { AutoIMEAddRefObject(); }

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG cr = InterlockedDecrement(&ref_);
    if (cr == 0) {
      AutoIMEReleaseObject();
      delete this;
    }
    return cr;
  }
  STDMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid,
                              void** ppvObject) override;
  STDMETHODIMP LockServer(BOOL fLock) override;

 private:
  LONG ref_ = 1;
};

class CTextService : public ITfTextInputProcessor,
                           public ITfKeyEventSink,
                           public ITfCompositionSink,
                           public ITfThreadMgrEventSink,
                           public ITfTextEditSink,
                           private IKeyTarget {
 public:
  CTextService() : ref_(1), ai_jobs_(std::make_shared<autoime::AiJobCenter>()) { AutoIMEAddRefObject(); }
  ~CTextService();

  // IUnknown
  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG cr = InterlockedDecrement(&ref_);
    if (cr == 0) {
      AutoIMEReleaseObject();
      delete this;
    }
    return cr;
  }

  // ITfTextInputProcessor
  STDMETHODIMP Activate(ITfThreadMgr* ptim, TfClientId tid) override;
  STDMETHODIMP Deactivate() override;

  // ITfKeyEventSink
  STDMETHODIMP OnSetFocus(BOOL fForeground) override;
  STDMETHODIMP OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                             BOOL* pfEaten) override;
  STDMETHODIMP OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                           BOOL* pfEaten) override;
  STDMETHODIMP OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                         BOOL* pfEaten) override;
  STDMETHODIMP OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam,
                       BOOL* pfEaten) override;
  STDMETHODIMP OnPreservedKey(ITfContext* pic, REFGUID rguid,
                              BOOL* pfEaten) override;

  // ITfCompositionSink
  STDMETHODIMP OnCompositionTerminated(TfEditCookie ecWrite,
                                       ITfComposition* pComposition) override;

  STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
  STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr*) override { return S_OK; }
  STDMETHODIMP OnSetFocus(ITfDocumentMgr* focus,
                           ITfDocumentMgr* previous) override;
  STDMETHODIMP OnPushContext(ITfContext*) override;
  STDMETHODIMP OnPopContext(ITfContext*) override;
  STDMETHODIMP OnEndEdit(ITfContext*, TfEditCookie, ITfEditRecord*) override;

 private:
  friend bool TestSegmentTsfCommit(const std::string&, const std::string&);
  friend int TestAiActionsFixture(int* checks);
  friend int TestAiRoutingFixture(int* checks);
  friend int TestAiCommitFixture(int* checks);
  friend int TestNeuralRankIdentityFixture(int* checks);
  friend int TestNeuralRankStaleFixture(int* checks);
  friend bool TestVocabularyIdsUnique();
  friend bool TestVocabularyRejection(const std::string& operation);
  friend struct AiTestAccess;
  // IKeyTarget: the router owns the callback de-duplication policy; these
  // hooks expose the engine/composition state and apply one key exactly once.
  bool Composing() override;
  bool AsciiMode() override;
  bool Sensitive() override;
  bool CaretFollowsDigit() override;
  bool ProgrammerMode() override;
  bool IsSupplementalKey(int keysym) override;
  bool PassProgrammerFlag() override;
  bool EngineReady() override;
  bool ProcessKey(int keysym, int rime_modifiers) override;
  bool EngineAnsweredLastKey() override;
  void ToggleMode() override;
  void CancelComposition() override;

  virtual bool HasEditorForegroundFocus();
  virtual HWND ClassicEditWindowForTarget() const;

  bool AdviseKeyEventSink();
  void UnadviseKeyEventSink();
  bool EnsureEngine();
  bool IsSensitiveContext(ITfContext* pic);
  void ApplyCompositionState(ITfContext* pic, bool has_commit,
                             const std::string& commit_utf8,
                             const RimeEngine::Snapshot& snap,
                             uint64_t segment_token = 0,
                             const std::wstring& suffix = {});
  bool EnsureComposition(ITfContext* pic);
  HRESULT UpdateCompositionText(ITfContext* pic,
                                const RimeEngine::Snapshot& snap);
  HRESULT FinalizeComposition(ITfContext* pic, const std::wstring& text,
                              const TfEditCookie* cookie = nullptr);
  void ApplySegmentCommit(ITfContext* pic, std::wstring text, uint64_t token);
  void AbortSegmentCommit();
  // Reverts the composition to the text/selection that existed before it
  // started (cancel path). Keeps the composition alive when the host refuses
  // the write so the user's pre-edit is never silently rewritten elsewhere.
  HRESULT RestoreComposition(ITfContext* pic, const TfEditCookie* cookie = nullptr);
  // Restores the saved origin when the host terminated the composition, using
  // the termination edit cookie (no reversible path is available there).
  void RestoreTerminatedOrigin(TfEditCookie ec);
  void ReleaseOrigin();
  // PLAN-078 follow-up: language bar item (taskbar icon) support.
 public:
  void OnLangBarToggleMode();
  UINT ShowLangBarMenu(POINT point, HMENU menu);
  // PLAN-003/PLAN-004: the language bar menu forwards the desktop entries to
  // the engine owner, which hosts the windows (it also owns the tables).
  bool OpenQuickAdd();
  bool OpenSettings();
  bool ProgrammerModeChecked();
  bool ToggleProgrammerMode();
  bool OpenSymbolChoices();
  bool OpenStrokeChoices();
 private:
  void AdviseThreadFocus();
  void UnadviseThreadFocus();
  ITfContext* FocusedContext() const;
  void RefreshLangBar();
  void PublishLangBar(bool enabled);
  void SwitchMode(ITfContext* context, bool show_hint = false);
  void ShowModeHint(ITfContext* context, const wchar_t* message = nullptr);
  void HideModeHint();
  void RefreshCandidateWindow(ITfContext* pic);
  bool CanUseFocusedEditor(ITfContext* context);
  bool OpenEmoji(ITfContext* context);
  bool OpenSymbol(ITfContext* context);
  bool OpenPanel(ITfContext* context, PanelKind kind);
  bool VoiceAction(ITfContext* context);
  bool VoiceTargetValid();
  bool StrokeEditorAllowed(ITfContext* context);
  void ClosePanel(bool restore_candidate = false);
  bool EmojiKey(ITfContext* context, const KeyEvent& key, bool apply);
  bool SameEmojiSelection(TfEditCookie ec);
  void SubmitEmoji(std::wstring text);
  bool OpenAi(ITfContext* context);
  bool AiKey(ITfContext* context, const KeyEvent& key, bool apply);
  bool LookupKey(ITfContext* context, const KeyEvent& key, bool apply);
  bool OpenQuickLookupFromContext(ITfContext* context);
  void BindAiCallbacks();
  void CloseAiResources();
  void CancelActiveAiJob();
  bool AiTargetValid();
  void EnsureAiImeSession();
  void RefreshAiImeSnapshot();
  bool RouteAiImeKey(const KeyEvent& key, bool apply);
  void DrainAiQuestionCommit();
  void RunAiAction(autoime::AiAction action);
  void PollAi();
  void AcceptAiResult(bool explicit_insert);
  void CopyAiResult(bool close_after);
  void ToggleAiLocation();
  void ShowCandidatePage(ITfContext* pic, const RimeEngine::Snapshot& snap);
  void ObserveChoiceKey(ITfContext* context, const KeyEvent& key);
  bool StartDashChoices();
  bool ShowChoices(ITfContext* context, bool dashes);
  void DismissChoices(const char* reason = "lifecycle");
  void SelectChoice(int index, uint64_t version);
  static bool SymbolScopeAllowed(ITfContext* context, TfEditCookie ec, ITfRange* caret);
  wchar_t CharacterBeforeCaret() const;
  void SelectCandidate(int page_index, uint64_t version);
  void ToggleSegmentAt(uint64_t version);
  void UpdateTextEditSink(ITfContext* context);
  bool CanOfferEnglish(ITfContext* context);
  bool BeginEnglishSelection(ITfContext* context, bool apply);
  bool EnglishSelectionKey(ITfContext* context, const KeyEvent& key, bool apply);
  void ObserveEnglishKey(ITfContext* context, const KeyEvent& key);
  void ScheduleEnglishQuery(ITfContext* context);
  void RefreshEnglishPage();
  void DrawEnglishPage();
  bool SendEnglishQuery(ITfContext* context, bool extended, bool keyboard_enabled,
                        const std::function<bool()>& send);
  bool LoadEnglishPage(const std::string& prefix, int page);
  void DismissEnglishPage();
  void SelectEnglishCandidate(int index, uint64_t version);
  // PLAN-029: personal vocabulary learning in the idle direct-typed English
  // path. Reads are bounded to the current token and its two boundaries.
  bool CanLearnVocabulary(ITfContext* context);
  bool LearningKeyboardEnabled();
  bool CanReadVocabularyField(ITfContext* context);
  bool VocabularyFieldSafe(ITfContext* context);
  bool LearningScopeSafe(ITfContext* context);
  bool ReadVocabularyWindow(ITfContext* context, VocabularyWordWindow* out,
                            ITfRange** new_anchor = nullptr,
                            ITfRange* previous_anchor = nullptr, int delta = 0,
                            bool* anchor_matches = nullptr);
  void ObserveVocabularyKey(ITfContext* context, const KeyEvent& key,
                            bool from_test = false);
  void ScheduleVocabularyRefresh(ITfContext* context);
  void RefreshVocabulary();
  void FlushVocabularyObservations();
  uint64_t NextVocabularyId();
  void CancelVocabularyLearning();
  void DropVocabularyConfirmation();
  void FlushVocabularyConfirmation();
  void QueueVocabularyConfirmation(const std::string& word,
                                   const std::string& prefix,
                                   uint64_t revision, ITfRange* anchor = nullptr,
                                   bool caret_known = false,
                                   DWORD expected_caret = 0);
  // Confirm a candidate directly from the current page.
  bool TrySelectCandidateByKey(int keysym, int rime_modifiers);
  bool ApplySelectedCandidate(int page_index, uint64_t version,
                              const std::wstring& suffix = {});
  // PLAN-025 optional local neural rerank/prediction view mapping (non-virtual).
  bool NeuralEnabled();
  void InvalidateNeuralView();
  void ClearNeuralContextAndView();
  void RedrawNeuralCandidateWindow();
  void PollNeural();
  bool ApplySelectedNeuralIdentity(const autoime::NativeCandidateIdentity& id,
                                   uint64_t version,
                                   const std::wstring& suffix = {});
  bool AdoptNeuralPrediction(const std::string& pred_utf8, uint64_t expected_version);
  bool OfferNeuralPrediction(const std::string& pred_utf8, uint64_t expected_version,
                             uint32_t pause_ms);
  bool ForgetNeuralSlot(int index, uint64_t version);
  bool NeuralSuggestionKey(ITfContext* context, const KeyEvent& key, bool apply);
  KeyEvent MakeKeyEvent(WPARAM wParam, LPARAM lParam) const;

  // Everything needed to undo this composition session (PLAN-070 T-02).
  struct CompositionOrigin {
    ITfRange* range = nullptr;  // clone of the original selection range
    std::wstring text;          // text the composition replaced
    bool had_selection = false;
  };

  LONG ref_ = 1;
  ITfThreadMgr* thread_mgr_ = nullptr;
  TfClientId client_id_ = 0;
  bool key_sink_advised_ = false;

  RimeEngine engine_;
  uintptr_t rime_session_ = 0;
  ITfContext* active_ctx_ = nullptr;   // context owning the open composition
  ITfContext* current_ctx_ = nullptr;  // context of the callback in flight
  ITfComposition* composition_ = nullptr;
  std::wstring composition_text_;
  CompositionOrigin origin_;
  CandidateWindow candidate_wnd_;
  ITfContext* emoji_context_ = nullptr;
  ITfRange* emoji_selection_ = nullptr;
  HWND emoji_owner_ = nullptr;
  HWND emoji_classic_edit_ = nullptr;
  DWORD emoji_start_ = 0;
  DWORD emoji_end_ = 0;
  uint64_t emoji_generation_ = 0;
  uint64_t emoji_candidate_version_ = 0;
  WPARAM emoji_confirm_vk_ = 0;
  HWND mode_hint_ = nullptr;
  ITfContext* choice_ctx_ = nullptr;
  ITfRange* choice_caret_ = nullptr;
  HWND choice_edit_ = nullptr;
  DWORD choice_offset_ = 0;
  bool dash_choices_ = false;
  ITfContext* text_edit_context_ = nullptr;
  DWORD text_edit_cookie_ = TF_INVALID_COOKIE;
  ITfRange* english_caret_ = nullptr;
  HWND english_edit_ = nullptr;
  DWORD english_offset_ = 0;
  std::string english_prefix_;
  RimeEngine::Snapshot english_page_;
  uint64_t english_version_ = uint64_t{1} << 62;
  bool english_query_pending_ = false;
  bool english_key_preserved_ = false;
  bool emoji_keys_preserved_[3]{};
  bool symbol_key_preserved_ = false;
  bool ai_key_preserved_ = false;
  bool lookup_key_preserved_ = false;
  uint64_t lookup_last_launch_tick_ = 0;
  std::shared_ptr<autoime::AiJobCenter> ai_jobs_;
  uint64_t ai_request_id_ = 0;
  uint64_t ai_epoch_ = 1;
  uint64_t ai_result_epoch_ = 0;
  autoime::AiAction ai_last_action_ = autoime::AiAction::kCorrect;
  bool ai_accepted_once_ = false;
  bool ai_applying_ = false;
  bool ai_callbacks_bound_ = false;
  uintptr_t ai_ime_session_ = 0;
  int ai_candidate_highlight_ = -1;
  std::wstring ai_original_input_;
  std::wstring ai_result_input_;
  // PLAN-027: explicit voice cleanup can always return to the saved preview.
  bool voice_preview_backup_valid_ = false;
  std::wstring voice_preview_backup_text_;
  std::wstring voice_preview_backup_original_;
  bool english_selecting_ = false;
  bool english_applying_ = false;
  autoime::VocabularyLearningState vocabulary_state_;
  uint64_t vocabulary_id_next_ = 0;
  std::vector<std::string> vocabulary_observe_pending_;
  std::vector<char> vocabulary_queued_keys_;
  unsigned vocabulary_batch_retry_ = 0;
  ITfRange* vocabulary_stream_anchor_ = nullptr;
  bool vocabulary_stream_caret_known_ = false;
  DWORD vocabulary_stream_caret_ = 0;
  uint64_t english_vocabulary_revision_ = 0;
  std::vector<uint8_t> english_candidate_sources_;
  bool vocabulary_refresh_pending_ = false;
  bool vocabulary_test_pending_ = false;
  KeyEvent vocabulary_test_key_;
  uint64_t vocabulary_test_generation_ = 0;
  bool vocabulary_confirmation_pending_ = false;
  ITfRange* vocabulary_confirmation_anchor_ = nullptr;
  bool vocabulary_confirmation_caret_known_ = false;
  DWORD vocabulary_confirmation_caret_ = 0;
  std::string vocabulary_confirmation_word_;
  std::string vocabulary_confirmation_prefix_;
  uint64_t vocabulary_confirmation_revision_ = 0;
  uint64_t vocabulary_confirmation_generation_ = 0;
  bool programmer_flag_ = false;
  uint64_t choice_version_ = uint64_t{1} << 63;
  // PLAN-004: cached per-user preferences; Get() re-reads the file when its
  // timestamp changed or once per second (F9: a key does pay a stamp query).
  autoime::UserSettingsCache settings_;
  // PLAN-004 F6: set by ProcessKey - true only when the engine was ready and
  // answered the last key; read by the router before handing a key back.
  bool key_answered_ = false;
  CLangBarItem* lang_bar_ = nullptr;
  DWORD thread_focus_cookie_ = TF_INVALID_COOKIE;

  KeyRouter router_;
  uint64_t generation_ = 1;
  uint64_t pending_segment_token_ = 0;
  uint64_t candidate_version_ = 0;  // page version shown by the window
  uint64_t candidate_generation_ = 0;
  size_t candidate_count_ = 0;      // candidates on that same page (T-06)
  // PLAN-025 neural state (per TSF service instance, native session unchanged).
  autoime::NeuralViewModel neural_view_;
  autoime::NeuralViewItem neural_sug_item_;
  bool neural_applying_prediction_ = false;
  size_t native_display_count_ = 0;
  int neural_poll_diag_req_status_ = 0;
  int neural_poll_diag_poll_status_ = 0;
  size_t neural_poll_diag_view_count_ = 0;
  bool neural_has_sug_ = false;
  bool neural_sug_is_prediction_ = false;
  uint64_t neural_job_id_ = 0;
  uint64_t neural_request_id_ = 0;
  uint64_t neural_req_version_ = 0;
  uint64_t neural_last_attempt_version_ = 0;
  uint64_t neural_client_token_ = 0;
  uint64_t neural_input_epoch_ = 0;
  uint64_t neural_context_epoch_ = 0;
  size_t neural_context_chars_ = 0;
  bool neural_context_live_ = false;
  bool neural_enabled_init_ = false;
  bool neural_enabled_cached_ = false;
  bool neural_supported_ = true;
  int neural_enabled_override_ = -1;
  uint64_t last_engine_retry_ms_ = 0;  // shared-engine reconnect rate (T-03)
  bool engine_composing_ = false;
  bool ascii_mode_ = false;
};

// Registry self-registration (register.cpp). Install failures roll back the
// keys added during this call; unregister only ever touches AutoIME keys.
HRESULT AutoIMESelfRegister(HINSTANCE instance);
HRESULT AutoIMESelfUnregister();

#endif  // AUTOIME_IME_H_
