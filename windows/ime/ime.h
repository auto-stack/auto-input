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
#include "user_settings.h"

#include <bitset>
#include <cstdio>
#include <string>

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

class CTextService final : public ITfTextInputProcessor,
                           public ITfKeyEventSink,
                           public ITfCompositionSink,
                           public ITfThreadMgrEventSink,
                           public ITfTextEditSink,
                           private IKeyTarget {
 public:
  CTextService() : ref_(1) { AutoIMEAddRefObject(); }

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
  void CloseEmoji(bool restore_candidate = false);
  bool EmojiKey(ITfContext* context, const KeyEvent& key, bool apply);
  bool SameEmojiSelection(TfEditCookie ec);
  void SubmitEmoji(std::wstring text);
  void ShowCandidatePage(ITfContext* pic, const RimeEngine::Snapshot& snap,
                         CandidateWindow::PageStyle style = CandidateWindow::PageStyle::kEngine);
  void ObserveChoiceKey(ITfContext* context, const KeyEvent& key);
  bool StartDashChoices();
  bool ShowChoices(ITfContext* context, bool dashes);
  void DismissChoices(const char* reason = "lifecycle");
  void SelectChoice(int index, uint64_t version);
  static bool SymbolScopeAllowed(ITfContext* context, TfEditCookie ec, ITfRange* caret);
  static bool SymbolSelectionAllowed(ITfContext* context, TfClientId client);
  bool SameSymbolTarget(ITfContext* context);
  bool SameSymbolCaret(ITfRange* current, TfEditCookie ec);
  bool InsertSymbolText(ITfContext* context, uint64_t version, const std::wstring& text);
  static LRESULT CALLBACK ChoiceEditProc(HWND edit, UINT msg, WPARAM wparam,
                                         LPARAM lparam, UINT_PTR id, DWORD_PTR data);
  bool LookupKey(ITfContext* context, const KeyEvent& key, bool apply);
  void QueryLookup(uint32_t page);
  void DrawLookup();
  void ConfirmLookup(int index, uint64_t version);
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
  bool LoadEnglishPage(const std::string& prefix, int page);
  void DismissEnglishPage();
  void SelectEnglishCandidate(int index, uint64_t version);
  // Confirm a candidate directly from the current page.
  bool TrySelectCandidateByKey(int keysym, int rime_modifiers);
  bool ApplySelectedCandidate(int page_index, uint64_t version,
                              const std::wstring& suffix = {});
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
  bool emoji_confirm_key_ = false;
  HWND mode_hint_ = nullptr;
  ITfContext* choice_ctx_ = nullptr;
  ITfRange* choice_caret_ = nullptr;
  HWND choice_edit_ = nullptr;
  DWORD choice_offset_ = 0;
  bool dash_choices_ = false;
  HWND choice_owner_ = nullptr;
  uint64_t choice_generation_ = 0;
  enum class LookupView { kNone = 0, kSymbol = 2 };
  enum class LookupStatus { kEmpty, kInvalid, kNoMatch, kUnavailable, kResults };
  LookupView lookup_view_ = LookupView::kNone;
  LookupStatus lookup_status_ = LookupStatus::kEmpty;
  std::string lookup_code_;
  RimeEngine::Snapshot lookup_page_;
  std::bitset<256> lookup_confirm_keys_;
  // A previewed lookup key belongs to that page until apply or key-up, even
  // if an edit/focus notification closes the page between TSF callbacks.
  struct LookupKeyClaim {
    WPARAM vk = 0;
    LPARAM message = 0;
    uint64_t version = 0;
    bool Matches(WPARAM key, LPARAM lparam) const {
      return vk && vk == key && message == lparam;
    }
  } lookup_key_claim_;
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
  bool emoji_keys_preserved_[2]{};
  bool english_selecting_ = false;
  bool english_applying_ = false;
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
  uint64_t last_engine_retry_ms_ = 0;  // shared-engine reconnect rate (T-03)
  bool engine_composing_ = false;
  bool ascii_mode_ = false;
};

// Registry self-registration (register.cpp). Install failures roll back the
// keys added during this call; unregister only ever touches AutoIME keys.
HRESULT AutoIMESelfRegister(HINSTANCE instance);
HRESULT AutoIMESelfUnregister();

#endif  // AUTOIME_IME_H_
