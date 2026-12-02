// AutoIME TSF text service - key routing, composition, candidates.
//
// PLAN-070 T-01 rewires the callbacks through KeyRouter:
//   * OnTestKeyDown only DECIDES (no engine mutation, no commit, no learning);
//   * OnKeyDown performs the single engine operation for that physical key,
//     reusing the decision cached by a preceding Test;
//   * repeated Test callbacks, Down-only hosts, auto-repeat and late callbacks
//     from a previous focus generation are all handled explicitly;
//   * Ctrl/Alt/Win shortcuts (including AltGr) stay with the host;
//   * password/sensitive input scopes and host-disabled contexts pass through;
//   * a single Shift click switches Chinese/English mode.
// Diagnostics are payload-free (stage/code/counters/timings only).
#include "ime.h"

#include <commctrl.h>
#include <inputscope.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwchar>
#include <functional>
#include <iterator>
#include <memory>
#include <new>

#include "diag.h"
#include "edit_model.h"
#include "english_candidates.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kModeHintClass[] = L"AutoInputModeHint";
constexpr GUID kEnglishSelectionGuid = {
    0x34e04d6a, 0xf480, 0x4b86, {0xbd, 0x41, 0x5e, 0x75, 0xd3, 0xb9, 0x1b, 0x20}};
constexpr TF_PRESERVEDKEY kEnglishSelectionChord = {
    VK_INSERT, TF_MOD_CONTROL | TF_MOD_SHIFT};
constexpr GUID kEmojiKeyIds[] = {
    {0xf62f8739, 0xaf01, 0x41d7, {0x8c, 0xb6, 0xb3, 0x77, 0x34, 0x55, 0x1b, 0xd0}},
    {0xd3388aa9, 0xe45a, 0x4d28, {0xa7, 0xad, 0x13, 0x7a, 0x1f, 0x04, 0x08, 0xd8}},
};
constexpr TF_PRESERVEDKEY kEmojiKeys[] = {
    {VK_F2, TF_MOD_CONTROL | TF_MOD_SHIFT},
    {VK_F1, TF_MOD_CONTROL | TF_MOD_SHIFT},
};

bool IsPhraseManagerHost() {
  static const bool is_phrase_manager = [] {
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    const wchar_t* filename = std::wcsrchr(path, L'\\');
    return _wcsicmp(filename ? filename + 1 : path,
                    L"autoime-phrase-manager.exe") == 0;
  }();
  return is_phrase_manager;
}

LRESULT CALLBACK ModeHintProc(HWND window, UINT message, WPARAM wparam,
                              LPARAM lparam) {
  if (message == WM_TIMER) {
    KillTimer(window, wparam);
    ShowWindow(window, SW_HIDE);
    return 0;
  }
  if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
  if (message == WM_PAINT) {
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(window, &paint);
    RECT rect{};
    GetClientRect(window, &rect);
    FillRect(dc, &rect, GetSysColorBrush(COLOR_INFOBK));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_INFOTEXT));
    HGDIOBJ old_font = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    wchar_t text[8]{};
    GetWindowTextW(window, text, ARRAYSIZE(text));
    DrawTextW(dc, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old_font);
    EndPaint(window, &paint);
    return 0;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

// Synchronous edit session runner: must be called on the UI thread while
// handling key events (TF_ES_SYNC).
class SyncEditSession final : public ITfEditSession {
 public:
  explicit SyncEditSession(std::function<HRESULT(TfEditCookie)> task)
      : ref_(1), task_(std::move(task)) {}

  STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfEditSession)) {
      *ppv = static_cast<ITfEditSession*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  STDMETHODIMP_(ULONG) AddRef() override {
    return InterlockedIncrement(&ref_);
  }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG cr = InterlockedDecrement(&ref_);
    if (cr == 0) delete this;
    return cr;
  }
  STDMETHODIMP DoEditSession(TfEditCookie ec) override {
    return task_ ? task_(ec) : E_FAIL;
  }
  void Disarm() { task_ = {}; }

 private:
  LONG ref_;
  std::function<HRESULT(TfEditCookie)> task_;
};

HRESULT RunSyncEdit(ITfContext* ctx, TfClientId tid, DWORD flags,
                    std::function<HRESULT(TfEditCookie)> task) {
  auto* session = new (std::nothrow) SyncEditSession(std::move(task));
  if (!session) return E_OUTOFMEMORY;
  HRESULT hr = E_FAIL;
  const HRESULT requested =
      ctx->RequestEditSession(tid, session, TF_ES_SYNC | flags, &hr);
  session->Disarm();
  session->Release();
  if (FAILED(requested)) return requested;
  if (hr == TF_S_ASYNC) return TF_E_SYNCHRONOUS;
  return hr;
}

HRESULT RunSyncEdit(ITfContext* ctx, TfClientId tid,
                    std::function<HRESULT(TfEditCookie)> task) {
  return RunSyncEdit(ctx, tid, TF_ES_READWRITE, std::move(task));
}

// GUID_PROP_INPUTSCOPE as published by InputScope.h. The SDK header only
// declares it; linking would require a symbol the TSF runtime does not export
// from a dedicated LIB, so keep the literal value here.
const GUID kPropInputScope = {
    0x1713dd5a, 0x68e7, 0x4a5b, {0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77,
                                0x8d}};

bool SymbolKeyboardEnabled(ITfContext* context) {
  ComPtr<ITfCompartmentMgr> manager;
  if (!context || FAILED(context->QueryInterface(IID_ITfCompartmentMgr,
                                                  reinterpret_cast<void**>(manager.GetAddressOf()))))
    return false;
  ComPtr<ITfCompartment> compartment;
  if (FAILED(manager->GetCompartment(GUID_COMPARTMENT_KEYBOARD_DISABLED,
                                     compartment.GetAddressOf())) || !compartment)
    return false;
  VARIANT value{};
  const HRESULT hr = compartment->GetValue(&value);
  const bool enabled = SUCCEEDED(hr) &&
      (value.vt == VT_EMPTY || (value.vt == VT_I4 && value.lVal == 0));
  VariantClear(&value);
  return enabled;
}

// Reads a range's text in UTF-16 chunks (surrogate pairs stay intact because
// the unit is WCHAR).
bool ReadRangeText(TfEditCookie ec, ITfRange* range, std::wstring* out) {
  out->clear();
  constexpr LONG kChunk = 512;
  std::wstring chunk(static_cast<size_t>(kChunk), L'\0');
  LONG offset = 0;
  for (;;) {
    ULONG fetched = 0;
    const HRESULT hr =
        range->GetText(ec, offset, &chunk[0], kChunk, &fetched);
    if (FAILED(hr)) return false;
    out->append(chunk.data(), static_cast<size_t>(fetched));
    if (fetched < static_cast<ULONG>(kChunk)) return true;
    offset += static_cast<LONG>(fetched);
  }
}

// Classic Edit controls (including WinForms TextBox) may expose only a TSF
// composition buffer. Their HWND belongs to the active document thread.
HWND FocusedClassicEditWindow() {
  const HWND edit = GetFocus();
  const HWND foreground = GetForegroundWindow();
  if (!edit || !foreground || GetAncestor(edit, GA_ROOT) != foreground ||
      GetWindowThreadProcessId(edit, nullptr) != GetCurrentThreadId())
    return nullptr;
  constexpr wchar_t kFormsEdit[] = L"WindowsForms10.EDIT.";
  wchar_t name[128]{};
  if (!GetClassNameW(edit, name, ARRAYSIZE(name)) ||
      (_wcsicmp(name, L"Edit") != 0 &&
       _wcsnicmp(name, kFormsEdit, ARRAYSIZE(kFormsEdit) - 1) != 0))
    return nullptr;
  return edit;
}

bool ClassicPassword(HWND edit) {
  return edit && ((GetWindowLongPtrW(edit, GWL_STYLE) & ES_PASSWORD) ||
                  SendMessageW(edit, EM_GETPASSWORDCHAR, 0, 0));
}

HWND FocusedClassicEdit() {
  HWND edit = FocusedClassicEditWindow();
  return ClassicPassword(edit) ? nullptr : edit;
}

bool ReadClassicSuffix(HWND edit, DWORD size, DWORD* caret, std::wstring* text) {
  if (!edit) return false;
  DWORD start = 0;
  DWORD end = 0;
  SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
               reinterpret_cast<LPARAM>(&end));
  if (start < size || start != end) return false;
  *caret = start;
  text->clear();
  if (size == 0) return true;
  const LRESULT line = SendMessageW(edit, EM_LINEFROMCHAR, start - 1, 0);
  if (line < 0) return false;
  const LRESULT first = SendMessageW(edit, EM_LINEINDEX, line, 0);
  if (first < 0 || static_cast<DWORD>(first) >= start) return false;
  const DWORD count = start - static_cast<DWORD>(first);
  if (count > MAXWORD || count < size) return false;
  std::unique_ptr<wchar_t[]> prefix(new (std::nothrow) wchar_t[count]);
  if (!prefix) return false;
  prefix[0] = static_cast<wchar_t>(count);  // EM_GETLINE's buffer capacity.
  const LRESULT copied = SendMessageW(edit, EM_GETLINE, line,
                                      reinterpret_cast<LPARAM>(prefix.get()));
  if (copied != count) return false;
  text->assign(prefix.get() + count - size, size);
  return true;
}

bool ClassicEditCaretFollowsDigit() {
  DWORD caret = 0;
  std::wstring text;
  return ReadClassicSuffix(FocusedClassicEdit(), 1, &caret, &text) &&
         text.front() >= L'0' && text.front() <= L'9';
}

ComPtr<ITfRange> RangeBeforeCaret(ITfContext* ctx, TfEditCookie ec, LONG size) {
  TF_SELECTION selection{};
  ULONG fetched = 0;
  if (FAILED(ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
      fetched != 1 || !selection.range)
    return {};
  ComPtr<ITfRange> caret;
  caret.Attach(selection.range);
  BOOL empty = FALSE;
  if (FAILED(caret->IsEmpty(ec, &empty)) || !empty) return {};
  if (!size) return caret;
  ComPtr<ITfRange> range;
  LONG moved = 0;
  if (FAILED(caret->Clone(range.GetAddressOf())) ||
      FAILED(range->ShiftStart(ec, -size, &moved, nullptr)) || moved != -size)
    return {};
  return range;
}

// The committed English token must have a visible boundary on both sides.
std::string TsfEnglishPrefix(ITfContext* context, TfEditCookie cookie,
                             ComPtr<ITfRange>* caret) {
  *caret = RangeBeforeCaret(context, cookie, 0);
  if (!*caret) return {};
  ComPtr<ITfRange> left, right;
  if (FAILED((*caret)->Clone(left.GetAddressOf())) ||
      FAILED((*caret)->Clone(right.GetAddressOf()))) return {};
  constexpr LONG limit = static_cast<LONG>(autoime::kEnglishCodeMax + 1);
  LONG before = 0, after = 0;
  if (FAILED(left->ShiftStart(cookie, -limit, &before, nullptr)) ||
      FAILED(right->ShiftEnd(cookie, 1, &after, nullptr)) ||
      before < -limit || before >= 0 || after < 0 || after > 1)
    return {};
  wchar_t text[limit]{};
  wchar_t next = L'\0';
  ULONG read = 0;
  if (FAILED(left->GetText(cookie, 0, text, -before, &read)) ||
      read != static_cast<ULONG>(-before))
    return {};
  if (after && (FAILED(right->GetText(cookie, 0, &next, 1, &read)) || read != 1))
    return {};
  return autoime::EnglishPrefix(std::wstring_view(text, -before),
                                before > -limit, next);
}

std::string ClassicEnglishPrefix(HWND edit, DWORD* offset) {
  if (!edit || (GetWindowLongPtrW(edit, GWL_STYLE) & ES_READONLY)) return {};
  DWORD start = 0, end = 0;
  SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
               reinterpret_cast<LPARAM>(&end));
  if (start != end || !start) return {};
  const LRESULT line = SendMessageW(edit, EM_LINEFROMCHAR, start, 0);
  if (line < 0) return {};
  const LRESULT first = SendMessageW(edit, EM_LINEINDEX, line, 0);
  const LRESULT length = SendMessageW(edit, EM_LINELENGTH, start, 0);
  if (first < 0 || length <= 0 || length > MAXWORD) return {};
  const DWORD column = start - static_cast<DWORD>(first);
  if (first > start || column > static_cast<DWORD>(length)) return {};
  std::wstring text(static_cast<size_t>(length), L'\0');
  text.front() = static_cast<wchar_t>(length);
  if (SendMessageW(edit, EM_GETLINE, line, reinterpret_cast<LPARAM>(text.data())) != length)
    return {};
  *offset = start;
  if (column == text.size() && SendMessageW(edit, EM_LINEINDEX, line + 1, 0) == start)
    return {};  // the word may continue on a wrapped display line
  bool starts_at_boundary = first == 0;
  if (first > 0 && column <= autoime::kEnglishCodeMax) {
    const auto previous = SendMessageW(edit, EM_LINEFROMCHAR, first - 1, 0);
    if (previous >= 0 && previous < line) {
      const auto previous_start = SendMessageW(edit, EM_LINEINDEX, previous, 0);
      if (previous_start >= 0 &&
          previous_start + SendMessageW(edit, EM_LINELENGTH, previous_start, 0) < first) {
        starts_at_boundary = true;
      }
    }
  }
  return autoime::EnglishPrefix(std::wstring_view(text).substr(0, column),
                                starts_at_boundary,
                                column < text.size() ? text[column] : L'\0');
}

constexpr const wchar_t* kDashChoices[] = {L"--", L"——"};
constexpr const wchar_t* kSymbolMenuChoices[] = {
    L"、", L"——", L"√", L"《", L"》", L"符号检索"};
constexpr int kSymbolMenuCount = ARRAYSIZE(kSymbolMenuChoices);
constexpr int kSymbolLookupIndex = kSymbolMenuCount - 1;

bool IsFlagCharacter(int keysym) {
  return (keysym >= 'a' && keysym <= 'z') ||
         (keysym >= 'A' && keysym <= 'Z') ||
         (keysym >= '0' && keysym <= '9') || keysym == '_' || keysym == '-';
}

}  // namespace

STDMETHODIMP CTextService::QueryInterface(REFIID riid, void** ppv) {
  *ppv = nullptr;
  if (IsEqualIID(riid, IID_IUnknown)) {
    *ppv = static_cast<ITfTextInputProcessor*>(this);
  } else if (IsEqualIID(riid, IID_ITfTextInputProcessor)) {
    *ppv = static_cast<ITfTextInputProcessor*>(this);
  } else if (IsEqualIID(riid, IID_ITfKeyEventSink)) {
    *ppv = static_cast<ITfKeyEventSink*>(this);
  } else if (IsEqualIID(riid, IID_ITfCompositionSink)) {
    *ppv = static_cast<ITfCompositionSink*>(this);
  } else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
    *ppv = static_cast<ITfThreadMgrEventSink*>(this);
  } else if (IsEqualIID(riid, IID_ITfTextEditSink)) {
    *ppv = static_cast<ITfTextEditSink*>(this);
  } else {
    return E_NOINTERFACE;
  }
  AddRef();
  return S_OK;
}

bool CTextService::AdviseKeyEventSink() {
  ITfKeystrokeMgr* keystroke_mgr = nullptr;
  if (FAILED(thread_mgr_->QueryInterface(IID_ITfKeystrokeMgr,
                                         reinterpret_cast<void**>(
                                             &keystroke_mgr))))
    return false;
  // fForeground=TRUE: same as the MS TSF sample and Weasel. FALSE was
  // observed to receive no key events at all.
  const HRESULT hr = keystroke_mgr->AdviseKeyEventSink(
      client_id_, static_cast<ITfKeyEventSink*>(this), TRUE);
  key_sink_advised_ = SUCCEEDED(hr);
  if (key_sink_advised_) {
    constexpr wchar_t description[] = L"Select an AutoInput English candidate";
    english_key_preserved_ = SUCCEEDED(keystroke_mgr->PreserveKey(
        client_id_, kEnglishSelectionGuid, &kEnglishSelectionChord,
        description, ARRAYSIZE(description) - 1));
    constexpr wchar_t emoji_description[] = L"Open the AutoInput emoji panel";
    for (size_t i = 0; i < ARRAYSIZE(kEmojiKeys); ++i) {
      emoji_keys_preserved_[i] = SUCCEEDED(keystroke_mgr->PreserveKey(
          client_id_, kEmojiKeyIds[i], &kEmojiKeys[i],
          emoji_description, ARRAYSIZE(emoji_description) - 1));
    }
  }
  keystroke_mgr->Release();
  ImeLog("AdviseKeyEventSink hr=0x%08lx foreground=1",
         static_cast<unsigned long>(hr));
  return key_sink_advised_;
}

void CTextService::UnadviseKeyEventSink() {
  if (!key_sink_advised_) return;
  ITfKeystrokeMgr* keystroke_mgr = nullptr;
  if (SUCCEEDED(thread_mgr_->QueryInterface(IID_ITfKeystrokeMgr,
                                            reinterpret_cast<void**>(
                                                &keystroke_mgr)))) {
    if (english_key_preserved_)
      keystroke_mgr->UnpreserveKey(kEnglishSelectionGuid, &kEnglishSelectionChord);
    for (size_t i = 0; i < ARRAYSIZE(kEmojiKeys); ++i) {
      if (emoji_keys_preserved_[i])
        keystroke_mgr->UnpreserveKey(kEmojiKeyIds[i], &kEmojiKeys[i]);
    }
    keystroke_mgr->UnadviseKeyEventSink(client_id_);
    keystroke_mgr->Release();
  }
  key_sink_advised_ = false;
  english_key_preserved_ = false;
  for (auto& preserved : emoji_keys_preserved_) preserved = false;
}

bool CTextService::EnsureEngine() {
  diag::Init();
  // Demanding work happens in the per-user engine owner; this adapter only
  // connects. Until the owner is reachable every key passes through (PLAN-070
  // T-04: first deploy is not the first key).
  if (!engine_.ready() || engine_.disabled()) {
    // PLAN-078 T-03: a lost/absent owner is retried on demand (bounded rate),
    // and the dead session is dropped so the reconnect creates a new one.
    if (engine_.remote() && !engine_.disabled()) {
      if (rime_session_) {
        engine_.DestroySession(rime_session_);
        rime_session_ = 0;
        engine_composing_ = false;
      }
      const uint64_t now = GetTickCount64();
      if (now - last_engine_retry_ms_ >= 2000) {
        last_engine_retry_ms_ = now;
        engine_.StartAsync();
      }
    }
    return false;
  }
  if (rime_session_ == 0) {
    rime_session_ = engine_.CreateSession();
    if (rime_session_) {
      bool disabled = false;
      if (engine_.GetStatus(rime_session_, &ascii_mode_, &disabled))
        RefreshLangBar();
      engine_composing_ = false;
      ImeLog("rime session=%zu ascii=%d", rime_session_, ascii_mode_ ? 1 : 0);
    }
  }
  return rime_session_ != 0;
}

STDMETHODIMP CTextService::Activate(ITfThreadMgr* ptim, TfClientId tid) {
  if (!ptim) return E_INVALIDARG;
  diag::Init();
  thread_mgr_ = ptim;
  thread_mgr_->AddRef();
  client_id_ = tid;
  router_.SetTarget(this);
  router_.OnFocus(generation_, true);
  // Shipped resources live next to the DLL (<install>\resources); deployment
  // and dictionary compilation run on a worker thread.
  {
    char module[MAX_PATH]{};
    GetModuleFileNameA(g_hInst, module, MAX_PATH);
    std::string module_dir(module);
    const size_t slash = module_dir.find_last_of("\\/");
    if (slash != std::string::npos) module_dir.resize(slash);
    engine_.SetModuleDir(module_dir);
    // PLAN-078 T-03: the per-user owner process is the only dictionary owner.
    engine_.SetRemote(true);
    engine_.StartAsync();
  }
  candidate_wnd_.SetSelectHandler(
      [this](int page_index, uint64_t version) {
        SelectCandidate(page_index, version);
      });
  candidate_wnd_.SetSegmentHandler([this](uint64_t version) {
    ToggleSegmentAt(version);
  });
  candidate_wnd_.SetForgetHandler([this](int index, uint64_t version) {
    if (active_ctx_ && composition_ && rime_session_ &&
        candidate_generation_ == generation_ && !IsSensitiveContext(active_ctx_) &&
        AcceptCandidateClick(version, candidate_version_, index, candidate_count_) &&
        engine_.ForgetLearnedCandidate(rime_session_, static_cast<size_t>(index), version)) {
      RefreshCandidateWindow(active_ctx_);
    }
  });
  candidate_wnd_.SetEmojiHandler([this](uint64_t version) {
    if (candidate_generation_ != generation_ || version != candidate_version_) return;
    ComPtr<ITfContext> focus;
    focus.Attach(FocusedContext());
    OpenEmoji(focus.Get());
  });
  candidate_wnd_.emoji().SetSubmit([this](std::wstring text) { SubmitEmoji(std::move(text)); });
  candidate_wnd_.emoji().SetCancel([this] { CloseEmoji(true); });
  candidate_wnd_.emoji().SetFavorite([this](const std::string& id, bool add, std::string* save) {
    return EnsureEngine() && engine_.SetEmojiFavorite(id, add, save);
  });
  // Caret-follow timer: re-query the host caret while the popup is visible so
  // window moves/zoom are picked up without another keypress.
  candidate_wnd_.SetRefreshHandler([this] {
    if (choice_ctx_ && !dash_choices_) {
      ComPtr<ITfContext> context(choice_ctx_);
      const auto version = candidate_version_;
      if (!version) return;  // Opening, closing, or synchronously committing.
      const bool valid = SameSymbolTarget(context.Get());
      if (version != candidate_version_) return;
      if (!valid) { DismissChoices("refresh-target"); return; }
      if (lookup_view_ == LookupView::kNone) {
        RimeEngine::Snapshot menu;
        menu.version = version;
        menu.candidates.assign(std::begin(kSymbolMenuChoices), std::end(kSymbolMenuChoices));
        ShowCandidatePage(context.Get(), menu, CandidateWindow::PageStyle::kSymbolMenu);
      } else {
        const auto snapshot = lookup_page_;
        ShowCandidatePage(context.Get(), snapshot, CandidateWindow::PageStyle::kLookup);
      }
      return;
    }
    if (english_query_pending_ || !english_prefix_.empty()) {
      RefreshEnglishPage();
      return;
    }
    if (!composition_) return;
    ITfContext* ctx = active_ctx_ ? active_ctx_ : current_ctx_;
    if (ctx) RefreshCandidateWindow(ctx);
  });
  // Windows loads the brand from the profile. This item occupies its native
  // input-mode slot and is registered per activation, including reactivation.
  {
    ITfLangBarItemMgr* mgr = nullptr;
    const HRESULT hr_qi = thread_mgr_->QueryInterface(
        IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&mgr));
    if (SUCCEEDED(hr_qi) && mgr) {
      auto* item = new (std::nothrow) CLangBarItem(this);
      if (item) {
        const HRESULT hr_add = mgr->AddItem(item);
        ImeLog("langbar add hr=0x%08lx", static_cast<unsigned long>(hr_add));
        if (hr_add == S_OK) {
          lang_bar_ = item;
          item->Show(TRUE);
        } else {
          item->Release();
        }
      }
      mgr->Release();
    } else {
      ImeLog("langbar mgr unavailable hr=0x%08lx",
             static_cast<unsigned long>(hr_qi));
    }
  }
  AdviseThreadFocus();
  RefreshLangBar();
  char detail[64];
  _snprintf_s(detail, sizeof(detail), _TRUNCATE, "tid=%u advise=%d",
              static_cast<unsigned>(tid),
              AdviseKeyEventSink() ? 1 : 0);
  ImeLog("activate %s", detail);
  diag::Event("service", "activate");
  // Engine loads lazily on first key so a missing rime.dll never blocks
  // switching input methods.
  return S_OK;
}

STDMETHODIMP CTextService::Deactivate() {
  ImeLog("deactivate");
  diag::Event("service", "deactivate");
  lookup_key_claim_ = {};
  lookup_confirm_keys_.reset();
  CloseEmoji();
  AbortSegmentCommit();
  DismissChoices();
  candidate_wnd_.Hide();
  if (mode_hint_) {
    DestroyWindow(mode_hint_);
    mode_hint_ = nullptr;
    UnregisterClassW(kModeHintClass, g_hInst);
  }
  candidate_wnd_.SetSelectHandler(nullptr);
  candidate_wnd_.SetSegmentHandler(nullptr);
  candidate_wnd_.SetForgetHandler(nullptr);
  candidate_wnd_.SetEmojiHandler(nullptr);
  candidate_wnd_.SetRefreshHandler(nullptr);
  UnadviseThreadFocus();
  UpdateTextEditSink(nullptr);
  if (lang_bar_) {
    ITfLangBarItemMgr* mgr = nullptr;
    if (thread_mgr_ &&
        SUCCEEDED(thread_mgr_->QueryInterface(
            IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&mgr))) &&
        mgr) {
      mgr->RemoveItem(lang_bar_);
      mgr->Release();
    }
    lang_bar_->Detach();
    lang_bar_->Release();
    lang_bar_ = nullptr;
  }
  UnadviseKeyEventSink();
  // Leaving the IME must not leave an unconfirmed pre-edit behind: restore
  // the original text/selection while the old context is still editable.
  if (composition_ && active_ctx_) {
    ITfContext* ctx = active_ctx_;
    ctx->AddRef();
    RestoreComposition(ctx);
    ctx->Release();
  }
  if (composition_) {
    composition_->Release();
    composition_ = nullptr;
  }
  if (active_ctx_) {
    active_ctx_->Release();
    active_ctx_ = nullptr;
  }
  composition_text_.clear();
  ReleaseOrigin();
  engine_composing_ = false;
  if (rime_session_) {
    engine_.DestroySession(rime_session_);
    rime_session_ = 0;
  }
  current_ctx_ = nullptr;
  router_.SetTarget(nullptr);
  if (thread_mgr_) {
    thread_mgr_->Release();
    thread_mgr_ = nullptr;
  }
  client_id_ = 0;
  return S_OK;
}

bool CTextService::IsSensitiveContext(ITfContext* pic) {
  if (!pic || !thread_mgr_) return false;
  if (ClassicPassword(FocusedClassicEditWindow())) return true;
  // 1. The host asked TSF to disable the IME (e.g. a password dialog).
  {
    ITfCompartmentMgr* mgr = nullptr;
    if (SUCCEEDED(thread_mgr_->QueryInterface(
            IID_ITfCompartmentMgr, reinterpret_cast<void**>(&mgr))) &&
        mgr) {
      ITfCompartment* comp = nullptr;
      if (SUCCEEDED(mgr->GetCompartment(GUID_COMPARTMENT_KEYBOARD_DISABLED,
                                        &comp)) &&
          comp) {
        VARIANT var;
        VariantInit(&var);
        bool disabled = false;
        if (SUCCEEDED(comp->GetValue(&var))) {
          if (var.vt == VT_I4) disabled = var.lVal != 0;
          VariantClear(&var);
        }
        comp->Release();
        mgr->Release();
        if (disabled) return true;
      } else {
        mgr->Release();
      }
    }
  }
  // 2. The caret sits in a password/sensitive input scope. Windows reports it
  // through GUID_PROP_INPUTSCOPE on the current selection range.
  bool sensitive = false;
  RunSyncEdit(pic, client_id_, TF_ES_READ, [&](TfEditCookie ec) -> HRESULT {
    ITfProperty* prop = nullptr;
    if (FAILED(pic->GetProperty(kPropInputScope, &prop)) || !prop)
      return S_FALSE;
    TF_SELECTION sel{};
    ULONG fetched = 0;
    if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel,
                                 &fetched)) ||
        fetched == 0 || !sel.range) {
      prop->Release();
      return S_FALSE;
    }
    VARIANT var;
    VariantInit(&var);
    const HRESULT hr = prop->GetValue(ec, sel.range, &var);
    sel.range->Release();
    if (SUCCEEDED(hr)) {
      IUnknown* unknown = nullptr;
      if (var.vt == VT_UNKNOWN) unknown = var.punkVal;
      if (var.vt == VT_DISPATCH && var.pdispVal)
        unknown = static_cast<IUnknown*>(var.pdispVal);
      if (unknown) {
        ITfInputScope* scope = nullptr;
        if (SUCCEEDED(unknown->QueryInterface(
                IID_ITfInputScope, reinterpret_cast<void**>(&scope))) &&
            scope) {
          InputScope* scopes = nullptr;
          UINT count = 0;
          if (SUCCEEDED(scope->GetInputScopes(&scopes, &count)) && scopes) {
            for (UINT i = 0; i < count; ++i) {
              if (scopes[i] == IS_PASSWORD ||
                  scopes[i] == IS_NUMERIC_PASSWORD)
                sensitive = true;
            }
            CoTaskMemFree(scopes);
          }
          scope->Release();
        }
      }
      VariantClear(&var);
    }
    prop->Release();
    return S_OK;
  });
  return sensitive;
}

void CTextService::AdviseThreadFocus() {
  ComPtr<ITfSource> source;
  if (SUCCEEDED(thread_mgr_->QueryInterface(IID_PPV_ARGS(source.GetAddressOf())))) {
    source->AdviseSink(IID_ITfThreadMgrEventSink,
                       static_cast<ITfThreadMgrEventSink*>(this),
                       &thread_focus_cookie_);
  }
}

void CTextService::UnadviseThreadFocus() {
  if (thread_focus_cookie_ == TF_INVALID_COOKIE) return;
  ComPtr<ITfSource> source;
  if (SUCCEEDED(thread_mgr_->QueryInterface(IID_PPV_ARGS(source.GetAddressOf()))))
    source->UnadviseSink(thread_focus_cookie_);
  thread_focus_cookie_ = TF_INVALID_COOKIE;
}

ITfContext* CTextService::FocusedContext() const {
  ComPtr<ITfDocumentMgr> document;
  ITfContext* context = nullptr;
  if (thread_mgr_ && SUCCEEDED(thread_mgr_->GetFocus(document.GetAddressOf())) &&
      document)
    document->GetTop(&context);
  return context;  // caller owns a reference
}

void CTextService::RefreshLangBar() {
  if (!lang_bar_) return;
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  const bool enabled = context && !IsSensitiveContext(context.Get());
  if (!enabled) HideModeHint();
  PublishLangBar(enabled);
}

void CTextService::PublishLangBar(bool enabled) {
  if (!lang_bar_) return;
  if (enabled) {
    ComPtr<ITfCompartmentMgr> manager;
    ComPtr<ITfCompartment> mode;
    if (SUCCEEDED(thread_mgr_->QueryInterface(
            IID_PPV_ARGS(manager.GetAddressOf()))) &&
        SUCCEEDED(manager->GetCompartment(
            GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION,
            mode.GetAddressOf()))) {
      VARIANT flags;
      VariantInit(&flags);
      if (SUCCEEDED(mode->GetValue(&flags)) &&
          (flags.vt == VT_EMPTY || flags.vt == VT_I4)) {
        const LONG prior = flags.vt == VT_I4 ? flags.lVal : 0;
        const LONG next = ascii_mode_ ? prior & ~TF_CONVERSIONMODE_NATIVE
                                      : prior | TF_CONVERSIONMODE_NATIVE;
        if (flags.vt == VT_EMPTY || prior != next) {
          flags.vt = VT_I4;
          flags.lVal = next;
          mode->SetValue(client_id_, &flags);
        }
      }
      VariantClear(&flags);
    }
  }
  if (lang_bar_) lang_bar_->Update(ascii_mode_, enabled);
}

STDMETHODIMP CTextService::OnSetFocus(ITfDocumentMgr*, ITfDocumentMgr*) {
  CloseEmoji();
  UpdateTextEditSink(nullptr);
  HideModeHint();
  DismissChoices("tsf-doc-focus");
  programmer_flag_ = false;
  RefreshLangBar();
  return S_OK;
}

STDMETHODIMP CTextService::OnPushContext(ITfContext*) {
  DismissChoices("tsf-context-push");
  UpdateTextEditSink(nullptr);
  RefreshLangBar();
  return S_OK;
}

STDMETHODIMP CTextService::OnPopContext(ITfContext*) {
  DismissChoices("tsf-context-pop");
  UpdateTextEditSink(nullptr);
  RefreshLangBar();
  return S_OK;
}

void CTextService::UpdateTextEditSink(ITfContext* context) {
  if (context == text_edit_context_) return;
  DismissEnglishPage();
  if (text_edit_context_) {
    ComPtr<ITfSource> source;
    if (SUCCEEDED(text_edit_context_->QueryInterface(
            IID_PPV_ARGS(source.GetAddressOf())))) {
      source->UnadviseSink(text_edit_cookie_);
    }
    text_edit_context_->Release();
    text_edit_context_ = nullptr;
    text_edit_cookie_ = TF_INVALID_COOKIE;
  }
  if (!context) return;
  ComPtr<ITfSource> source;
  if (SUCCEEDED(context->QueryInterface(IID_PPV_ARGS(source.GetAddressOf()))) &&
      SUCCEEDED(source->AdviseSink(IID_ITfTextEditSink,
                                   static_cast<ITfTextEditSink*>(this),
                                   &text_edit_cookie_))) {
    text_edit_context_ = context;
    context->AddRef();
  }
}

bool CTextService::CanOfferEnglish(ITfContext* context) {
  if (!context || !ascii_mode_ || english_applying_ || composition_ ||
      !settings_.Get().english_candidates)
    return false;
  TF_STATUS status{};
  if (FAILED(context->GetStatus(&status)) || (status.dwStaticFlags & TF_SD_READONLY))
    return false;
  const HWND focus = GetFocus();
  if (!focus || GetAncestor(focus, GA_ROOT) != GetForegroundWindow()) return false;
  ComPtr<ITfContext> active;
  active.Attach(FocusedContext());
  return active.Get() == context && !IsSensitiveContext(context);
}

void CTextService::DismissEnglishPage() {
  if (english_query_pending_ || !english_prefix_.empty())
    candidate_wnd_.Hide();
  english_query_pending_ = false;
  english_selecting_ = false;
  english_prefix_.clear();
  english_page_ = {};
  english_edit_ = nullptr;
  english_offset_ = 0;
  if (english_caret_) {
    english_caret_->Release();
    english_caret_ = nullptr;
  }
}

void CTextService::ScheduleEnglishQuery(ITfContext* context) {
  DismissEnglishPage();
  if (context == text_edit_context_ &&
      candidate_wnd_.EnsureCreated(GetFocus())) {
    english_query_pending_ = true;
    candidate_wnd_.RefreshAfterInput();
  }
}

STDMETHODIMP CTextService::OnEndEdit(ITfContext* context, TfEditCookie cookie,
                                    ITfEditRecord* record) {
  if (context == choice_ctx_ && !dash_choices_) {
    const uint64_t version = choice_version_;
    const GUID* scopes[] = {&kPropInputScope};
    BOOL moved = FALSE;
    ComPtr<IEnumTfRanges> changes;
    ComPtr<ITfRange> changed;
    ULONG count = 0;
    const bool invalidate = !record || FAILED(record->GetSelectionStatus(&moved)) || moved ||
        FAILED(record->GetTextAndPropertyUpdates(TF_GTP_INCL_TEXT, scopes, ARRAYSIZE(scopes),
                                                  changes.GetAddressOf())) ||
        !changes || changes->Next(1, changed.GetAddressOf(), &count) != S_FALSE;
    if (invalidate && version == choice_version_) DismissChoices("tsf-edit-change");
  }
  if (context == emoji_context_ && record) {
    BOOL moved = FALSE;
    record->GetSelectionStatus(&moved);
    ComPtr<IEnumTfRanges> changes;
    ComPtr<ITfRange> changed;
    ULONG count = 0;
    if (moved || (SUCCEEDED(record->GetTextAndPropertyUpdates(
          TF_GTP_INCL_TEXT, nullptr, 0, changes.GetAddressOf())) &&
          changes && changes->Next(1, changed.GetAddressOf(), &count) == S_OK && count))
      CloseEmoji(true);
  }
  if (context != text_edit_context_ || english_applying_ || !record) return S_OK;
  if (!ascii_mode_ || !settings_.Get().english_candidates) {
    DismissEnglishPage();
    return S_OK;
  }
  ComPtr<IEnumTfRanges> changed;
  if (SUCCEEDED(record->GetTextAndPropertyUpdates(
                    TF_GTP_INCL_TEXT, nullptr, 0, changed.GetAddressOf())) &&
      changed) {
    ComPtr<ITfRange> range;
    ULONG count = 0;
    if (changed->Next(1, range.GetAddressOf(), &count) == S_OK && count) {
      ScheduleEnglishQuery(context);
      return S_OK;
    }
  }
  BOOL selection_changed = FALSE;
  if (!english_prefix_.empty() &&
      SUCCEEDED(record->GetSelectionStatus(&selection_changed)) &&
      selection_changed) {
    if (english_edit_) {
      DWORD offset = 0;
      if (ClassicEnglishPrefix(english_edit_, &offset) != english_prefix_ ||
          offset != english_offset_) DismissEnglishPage();
    } else {
      ComPtr<ITfRange> caret;
      LONG comparison = 0;
      if (TsfEnglishPrefix(context, cookie, &caret) != english_prefix_ ||
          !english_caret_ || FAILED(caret->CompareEnd(
              cookie, english_caret_, TF_ANCHOR_END, &comparison)) ||
          comparison != 0) DismissEnglishPage();
    }
  }
  return S_OK;
}

void CTextService::ObserveEnglishKey(ITfContext* context, const KeyEvent& key) {
  switch (key.vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
      // Keep a page open while the explicit selection chord is being pressed.
      return;
    default:
      break;
  }
  if (!CanOfferEnglish(context)) {
    UpdateTextEditSink(nullptr);
    DismissEnglishPage();
    return;
  }
  UpdateTextEditSink(context);
  DismissEnglishPage();
  if (!key.mods.ctrl && !key.mods.alt && !key.mods.win &&
      ((key.vk >= 'A' && key.vk <= 'Z') || key.vk == VK_BACK)) {
    // Classic Edit may not report host-owned text changes through TSF.
    // The posted refresh runs after the editor has applied the original key.
    ScheduleEnglishQuery(context);
  }
}

bool CTextService::BeginEnglishSelection(ITfContext* context, bool apply) {
  if (english_prefix_.empty() || context != text_edit_context_ ||
      !CanOfferEnglish(context)) return false;
  if (apply && !english_selecting_) {
    english_selecting_ = true;
    DrawEnglishPage();
  }
  return true;
}

bool CTextService::EnglishSelectionKey(ITfContext* context, const KeyEvent& key,
                                       bool apply) {
  if (key.vk == kEnglishSelectionChord.uVKey && key.mods.ctrl && key.mods.shift &&
      !key.mods.alt && !key.mods.win)
    return BeginEnglishSelection(context, apply && !key.repeat);
  if (!english_selecting_ || english_prefix_.empty() ||
      context != text_edit_context_ || !CanOfferEnglish(context) ||
      key.mods.ctrl || key.mods.alt || key.mods.win || key.mods.shift) return false;
  if (key.vk == VK_ESCAPE) {
    if (apply) DismissEnglishPage();
    return true;
  }
  if (key.vk == VK_PRIOR || key.vk == VK_NEXT) {
    const int page = english_page_.page_no;
    const int next = page + (key.vk == VK_PRIOR ? -1 : 1);
    if (apply && ((next >= 0 && next < page) ||
                  (next > page && !english_page_.is_last_page))) {
      if (LoadEnglishPage(english_prefix_, next)) DrawEnglishPage();
      else DismissEnglishPage();
    }
    return true;
  }
  const int count = static_cast<int>(english_page_.candidates.size());
  if (key.vk == VK_LEFT || key.vk == VK_RIGHT) {
    if (apply) {
      english_page_.highlighted = (english_page_.highlighted + count +
                                    (key.vk == VK_LEFT ? -1 : 1)) % count;
      DrawEnglishPage();
    }
    return true;
  }
  const int index = key.vk == VK_RETURN ? english_page_.highlighted :
      CandidateDigitIndex(static_cast<int>(key.vk), count);
  if (index < 0) return false;
  if (apply) SelectEnglishCandidate(index, english_page_.version);
  return true;
}

void CTextService::RefreshEnglishPage() {
  ComPtr<ITfContext> context = text_edit_context_;
  if (!CanOfferEnglish(context.Get())) {
    DismissEnglishPage();
    return;
  }
  const bool querying = english_query_pending_;
  HWND edit = FocusedClassicEdit();
  DWORD offset = 0;
  LONG moved = 0;
  ComPtr<ITfRange> caret;
  std::string prefix;
  if (edit) {
    prefix = ClassicEnglishPrefix(edit, &offset);
  } else {
    RunSyncEdit(context.Get(), client_id_, TF_ES_READ, [&](TfEditCookie ec) {
      prefix = TsfEnglishPrefix(context.Get(), ec, &caret);
      if (!querying && caret && english_caret_) {
        if (FAILED(caret->CompareEnd(ec, english_caret_, TF_ANCHOR_END, &moved)))
          moved = 1;
      }
      return S_OK;
    });
  }
  if (prefix.empty()) {
    DismissEnglishPage();
    return;
  }
  if (!querying) {
    if (prefix == english_prefix_ && edit == english_edit_ &&
        (edit ? offset == english_offset_ : caret && english_caret_ && !moved)) {
      DrawEnglishPage();
    } else {
      DismissEnglishPage();
    }
    return;
  }
  if (!LoadEnglishPage(prefix, 0)) {
    DismissEnglishPage();
    return;
  }
  english_query_pending_ = false;
  english_edit_ = edit;
  english_offset_ = offset;
  english_caret_ = caret.Detach();
  english_prefix_ = std::move(prefix);
  DrawEnglishPage();
}

bool CTextService::LoadEnglishPage(const std::string& prefix, int page) {
  std::vector<std::wstring> candidates;
  bool more = false;
  if (!engine_.ready() ||
      !engine_.EnglishCandidates(prefix, page, &candidates, &more) ||
      candidates.empty())
    return false;
  english_page_.candidates = std::move(candidates);
  english_page_.page_no = page;
  english_page_.is_last_page = !more;
  english_page_.highlighted = 0;
  english_page_.version = ++english_version_;
  return true;
}

void CTextService::DrawEnglishPage() {
  english_page_.preedit_utf16 = english_selecting_
      ? (english_page_.page_no || !english_page_.is_last_page
             ? L"← → 选择，PgUp / PgDn 翻页，Enter 确认"
             : L"← → 选择，Enter 确认")
      : L"";
  ShowCandidatePage(text_edit_context_, english_page_);
}

void CTextService::SelectEnglishCandidate(int index, uint64_t version) {
  ComPtr<ITfContext> context = text_edit_context_;
  if (!AcceptCandidateClick(version, english_page_.version, index,
                            english_page_.candidates.size()) ||
      !CanOfferEnglish(context.Get())) {
    DismissEnglishPage();
    return;
  }
  const std::wstring replacement = english_page_.candidates[index];
  const std::string prefix = english_prefix_;
  const auto length = static_cast<LONG>(prefix.size());
  english_applying_ = true;
  if (english_edit_) {
    HWND edit = FocusedClassicEdit();
    DWORD offset = 0;
    if (edit == english_edit_ && ClassicEnglishPrefix(edit, &offset) == prefix &&
        offset == english_offset_) {
      SendMessageW(edit, EM_SETSEL, offset - length, offset);
      if (GetFocus() == edit)
        SendMessageW(edit, EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(replacement.c_str()));
    }
  } else if (english_caret_) {
    ComPtr<ITfRange> original = english_caret_;
    RunSyncEdit(context.Get(), client_id_, [&](TfEditCookie ec) {
      ComPtr<ITfRange> caret;
      if (TsfEnglishPrefix(context.Get(), ec, &caret) != prefix) return S_FALSE;
      LONG compare = 0;
      if (FAILED(caret->CompareEnd(ec, original.Get(), TF_ANCHOR_END, &compare)) ||
          compare != 0)
        return S_FALSE;
      auto range = RangeBeforeCaret(context.Get(), ec, length);
      if (!range) return S_FALSE;
      const HRESULT hr = range->SetText(ec, 0, replacement.c_str(),
                                         static_cast<LONG>(replacement.size()));
      if (SUCCEEDED(hr) && SUCCEEDED(range->Collapse(ec, TF_ANCHOR_END))) {
        TF_SELECTION selection{};
        selection.range = range.Get();
        selection.style.ase = TF_AE_END;
        context->SetSelection(ec, 1, &selection);
      }
      return hr;
    });
  }
  english_applying_ = false;
  DismissEnglishPage();
}

KeyEvent CTextService::MakeKeyEvent(WPARAM wParam, LPARAM lParam) const {
  KeyEvent key;
  key.vk = wParam;
  key.mods.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
  key.mods.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
  key.mods.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
  key.mods.win = (GetKeyState(VK_LWIN) & 0x8000) != 0 ||
                 (GetKeyState(VK_RWIN) & 0x8000) != 0;
  key.repeat = (lParam & (1 << 30)) != 0;
  return key;
}

bool CTextService::Composing() { return engine_composing_; }
bool CTextService::AsciiMode() { return ascii_mode_; }
bool CTextService::EngineReady() { return EnsureEngine(); }
bool CTextService::Sensitive() { return IsSensitiveContext(current_ctx_); }
bool CTextService::ProgrammerMode() { return settings_.Get().programmer_mode; }

wchar_t CTextService::CharacterBeforeCaret() const {
  if (!current_ctx_ || composition_) return 0;
  DWORD caret = 0;
  std::wstring suffix;
  if (ReadClassicSuffix(FocusedClassicEdit(), 1, &caret, &suffix))
    return suffix.front();
  wchar_t character = 0;
  const HRESULT hr = RunSyncEdit(current_ctx_, client_id_, TF_ES_READ,
                                 [&](TfEditCookie ec) {
    auto range = RangeBeforeCaret(current_ctx_, ec, 1);
    std::wstring text;
    if (!range || !ReadRangeText(ec, range.Get(), &text) || text.size() != 1)
      return S_FALSE;
    character = text.front();
    return S_OK;
  });
  return hr == S_OK ? character : 0;
}

bool CTextService::IsSupplementalKey(int keysym) {
  if (choice_ctx_)
    return dash_choices_ && (keysym == 0xff1b || (keysym >= '1' && keysym < '1' + ARRAYSIZE(kDashChoices)));
  return keysym == '-' && !programmer_flag_ && ProgrammerMode() &&
         CharacterBeforeCaret() == L'-';
}

bool CTextService::PassProgrammerFlag() { return programmer_flag_; }

bool CTextService::ProgrammerModeChecked() { return ProgrammerMode(); }

bool CTextService::ToggleProgrammerMode() {
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  if (!context || IsSensitiveContext(context.Get()) || !EnsureEngine())
    return false;
  return engine_.ToggleProgrammerMode();
}

bool CTextService::OpenQuickAdd() {
  if (!EnsureEngine()) return false;
  return engine_.OpenUi(1);
}

bool CTextService::OpenSettings() {
  if (!EnsureEngine()) return false;
  return engine_.OpenUi(2);
}

bool CTextService::CaretFollowsDigit() {
  ITfContext* ctx = current_ctx_;
  if (!ctx || composition_) return false;
  bool follows_digit = false;
  const HRESULT hr = RunSyncEdit(ctx, client_id_, TF_ES_READ,
                                 [&](TfEditCookie ec) -> HRESULT {
    TF_SELECTION selection{};
    ULONG fetched = 0;
    const HRESULT selected =
        ctx->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
    if (FAILED(selected) || fetched != 1 || !selection.range) return S_FALSE;
    ITfRange* range = nullptr;
    const HRESULT cloned = selection.range->Clone(&range);
    selection.range->Release();
    if (FAILED(cloned) || !range) return S_FALSE;
    BOOL empty = FALSE;
    LONG moved = 0;
    ULONG length = 0;
    wchar_t before = 0;
    const HRESULT selection_empty = range->IsEmpty(ec, &empty);
    if (SUCCEEDED(selection_empty) && !empty) {
      range->Release();
      return S_OK;
    }
    if (SUCCEEDED(selection_empty) &&
        SUCCEEDED(range->ShiftStart(ec, -1, &moved, nullptr)) && moved == -1 &&
        SUCCEEDED(range->GetText(ec, 0, &before, 1, &length)) && length == 1) {
      follows_digit = before >= L'0' && before <= L'9';
      range->Release();
      return S_OK;
    }
    range->Release();
    return S_FALSE;
  });
  return hr == S_OK ? follows_digit : ClassicEditCaretFollowsDigit();
}

bool CTextService::ProcessKey(int keysym, int rime_modifiers) {
  // PLAN-004 F6: until the engine has answered this key, "not consumed" means
  // "not answered", never "declined" (see KeyRouter::OnKeyDown).
  key_answered_ = false;
  if (!EnsureEngine()) return false;
  if (pending_segment_token_) CancelComposition();
  if (!ascii_mode_ && !engine_composing_ && IsSupplementalKey(keysym)) {
    key_answered_ = true;
    if (!choice_ctx_) return StartDashChoices();
    if (keysym == 0xff1b) DismissChoices();
    else SelectChoice(keysym - '1', candidate_version_);
    return true;
  }
  // PLAN-078 follow-up: a digit over a visible page always selects the
  // candidate carrying that label. Some compositions (explicit uppercase table
  // codes such as `SQ`) make librime append the digit to the code, so `1`
  // became `SQ1` instead of committing the single candidate.
  if (TrySelectCandidateByKey(keysym, rime_modifiers)) return true;
  LARGE_INTEGER start{}, end{}, freq{};
  QueryPerformanceCounter(&start);
  const bool consumed =
      engine_.ProcessKey(rime_session_, keysym, rime_modifiers);
  if (!engine_.ready()) {
    // PLAN-078 T-03: the owner disappeared mid-composition. Restore the
    // document to the text that existed before the composition instead of
    // leaving a pre-edit the host can no longer complete.
    diag::Event("engine", "lost_while_composing");
    if (composition_) CancelComposition();
    return false;
  }
  // The call came back from a ready engine with a live session.
  key_answered_ = true;
  bool has_commit = false;
  uint64_t segment_token = 0;
  const std::string commit = engine_.TakeCommit(rime_session_, &has_commit,
                                               nullptr, &segment_token);
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap)) {
    snap = RimeEngine::Snapshot{};
  }
  // A visible page counts as composing even when the engine reports an empty
  // composition length: digits must select, and focus loss must cancel.
  engine_composing_ = snap.is_composing || !snap.candidates.empty();
  bool disabled = false;
  engine_.GetStatus(rime_session_, &ascii_mode_, &disabled);
  ApplyCompositionState(current_ctx_ ? current_ctx_ : active_ctx_, has_commit,
                        commit, snap, segment_token);
  QueryPerformanceCounter(&end);
  QueryPerformanceFrequency(&freq);
  const long long us = freq.QuadPart
                           ? (end.QuadPart - start.QuadPart) * 1000000 /
                                 freq.QuadPart
                           : 0;
  diag::Count("key", "latency_us", us);
  return consumed;
}

void CTextService::ToggleMode() { SwitchMode(current_ctx_, true); }

bool CTextService::EngineAnsweredLastKey() { return key_answered_; }

void CTextService::OnLangBarToggleMode() {
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  SwitchMode(context.Get());
}

void CTextService::SwitchMode(ITfContext* context, bool show_hint) {
  if (!context || IsSensitiveContext(context) || !EnsureEngine()) return;
  CloseEmoji();
  const uint64_t generation = generation_;
  const uintptr_t session = rime_session_;
  bool ascii = false;
  bool disabled = false;
  if (!engine_.GetStatus(session, &ascii, &disabled) || disabled) return;
  if (engine_composing_ || composition_) CancelComposition();
  const bool next = !ascii;
  if (!engine_.SetOption(session, "ascii_mode", next) ||
      !engine_.GetStatus(session, &ascii, &disabled) || disabled ||
      ascii != next || generation_ != generation || rime_session_ != session)
    return;
  ascii_mode_ = ascii;
  UpdateTextEditSink(nullptr);
  DismissChoices();
  programmer_flag_ = false;
  PublishLangBar(true);
  if (show_hint) ShowModeHint(context);
  else HideModeHint();
  ImeLog("langbar mode confirmed ascii=%d", ascii_mode_ ? 1 : 0);
  diag::Event("mode", ascii_mode_ ? "ascii" : "chinese");
}

void CTextService::ShowModeHint(ITfContext* context, const wchar_t* message) {
  ComPtr<ITfContext> focused;
  focused.Attach(FocusedContext());
  const HWND foreground = GetForegroundWindow();
  DWORD process = 0;
  if (!foreground || focused.Get() != context ||
      !GetWindowThreadProcessId(foreground, &process) || process != GetCurrentProcessId())
    return;
  if (!IsWindow(mode_hint_)) {
    WNDCLASSW cls{};
    cls.lpfnWndProc = ModeHintProc;
    cls.hInstance = g_hInst;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.lpszClassName = kModeHintClass;
    RegisterClassW(&cls);
    mode_hint_ = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW |
                                     WS_EX_TOPMOST | WS_EX_TRANSPARENT,
                                 kModeHintClass, L"", WS_POPUP | WS_BORDER,
                                 0, 0, 0, 0, foreground, nullptr, g_hInst,
                                 nullptr);
    if (!mode_hint_) return;
  } else {
    SetWindowLongPtrW(mode_hint_, GWLP_HWNDPARENT,
                      reinterpret_cast<LONG_PTR>(foreground));
  }
  RECT window{};
  if (!GetWindowRect(foreground, &window)) return;
  const UINT dpi = GetDpiForWindow(foreground);
  const int width = MulDiv(message ? 136 : 70, dpi ? dpi : 96, 96);
  const int height = MulDiv(30, dpi ? dpi : 96, 96);
  SetWindowTextW(mode_hint_, message ? message : ascii_mode_ ? L"英文" : L"中文");
  SetWindowPos(mode_hint_, HWND_TOPMOST, (window.left + window.right - width) / 2,
               window.top + height, width, height,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(mode_hint_, nullptr, TRUE);
  if (SetTimer(mode_hint_, 1, 1000, nullptr))
    diag::Event("mode", "hint_shown");
  else
    HideModeHint();
}

void CTextService::HideModeHint() {
  if (!mode_hint_) return;
  KillTimer(mode_hint_, 1);
  ShowWindow(mode_hint_, SW_HIDE);
}

bool CTextService::OpenSymbolChoices() {
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  bool ascii = false, disabled = false;
  if (!CanUseFocusedEditor(context.Get()) || !EnsureEngine() ||
      !engine_.GetStatus(rime_session_, &ascii, &disabled) || ascii || disabled ||
      composition_ || engine_composing_ || pending_segment_token_)
    return false;
  CloseEmoji();
  programmer_flag_ = false;
  return ShowChoices(context.Get(), false);
}

bool CTextService::StartDashChoices() {
  if (const HWND edit = FocusedClassicEdit()) {
    DWORD caret = 0;
    std::wstring suffix;
    if (!ReadClassicSuffix(edit, 1, &caret, &suffix) || suffix != L"-") return false;
    // CUAS Edit forwards a TSF insertion asynchronously. Use the same local
    // Edit surface that supplied the caret so the page anchors the actual pair.
    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"-"));
  } else if (FAILED(FinalizeComposition(current_ctx_, L"-"))) {
    return false;
  }
  ShowChoices(current_ctx_, true);
  return true;
}

bool CTextService::ShowChoices(ITfContext* context, bool dashes) {
  DismissChoices();
  if (!dashes) {
    // Classic Edit's real selection is authoritative when CUAS mirrors edits
    // asynchronously. Other editors must supply both a TSF caret and a sink.
    const HWND owner = GetFocus();
    const uint64_t generation = generation_;
    const HWND edit = FocusedClassicEdit();
    const uint64_t opening = ++choice_version_;
    choice_ctx_ = context;
    choice_ctx_->AddRef();
    choice_owner_ = owner;
    choice_generation_ = generation;
    choice_edit_ = edit;
    const auto abort_open = [&] {
      if (opening == choice_version_) DismissChoices();
      else if (!choice_ctx_ && text_edit_context_ == context) UpdateTextEditSink(nullptr);
      return false;
    };
    if (edit) {
      if (!SetWindowSubclass(edit, ChoiceEditProc, reinterpret_cast<UINT_PTR>(this),
                             reinterpret_cast<DWORD_PTR>(this))) return abort_open();
      DWORD offset = 0;
      std::wstring unused;
      if (!ReadClassicSuffix(edit, 0, &offset, &unused) || opening != choice_version_)
        return abort_open();
      choice_offset_ = offset;
    } else {
      UpdateTextEditSink(context);
      if (opening != choice_version_ || text_edit_context_ != context) return abort_open();
      ComPtr<ITfRange> caret;
      const HRESULT read = RunSyncEdit(context, client_id_, TF_ES_READ, [&](TfEditCookie ec) {
        caret = RangeBeforeCaret(context, ec, 0);
        return caret && SymbolScopeAllowed(context, ec, caret.Get()) ? S_OK : S_FALSE;
      });
      if (read != S_OK || opening != choice_version_) return abort_open();
      choice_caret_ = caret.Detach();
    }
    if (!SameSymbolTarget(context) || opening != choice_version_) return abort_open();
    RimeEngine::Snapshot snap;
    snap.version = opening;
    snap.candidates.assign(std::begin(kSymbolMenuChoices), std::end(kSymbolMenuChoices));
    ShowCandidatePage(context, snap, CandidateWindow::PageStyle::kSymbolMenu);
    if (candidate_wnd_.visible()) return true;
    DismissChoices();
    return false;
  }
  constexpr LONG chars = 2;
  const HRESULT captured = RunSyncEdit(context, client_id_, TF_ES_READ,
                                      [&](TfEditCookie ec) {
    auto range = RangeBeforeCaret(context, ec, chars);
    std::wstring text;
    if (!range || (dashes && (!ReadRangeText(ec, range.Get(), &text) || text != L"--")))
      return S_FALSE;
    choice_caret_ = range.Detach();
    return S_OK;
  });
  if (captured != S_OK) {
    HWND edit = FocusedClassicEdit();
    std::wstring text;
    if (!ReadClassicSuffix(edit, chars, &choice_offset_, &text) ||
        (dashes && text != L"--")) return false;
    choice_edit_ = edit;
  }
  choice_ctx_ = context;
  choice_ctx_->AddRef();
  dash_choices_ = dashes;
  RimeEngine::Snapshot snap;
  snap.version = ++choice_version_;
  snap.candidates.assign(std::begin(kDashChoices), std::end(kDashChoices));
  ShowCandidatePage(context, snap);
  return true;
}

void CTextService::DismissChoices(const char* reason) {
  if (!choice_ctx_) return;
  if (!dash_choices_) ImeLog("symbol lookup close stage=%d reason=%s",
                              static_cast<int>(lookup_view_), reason);
  ComPtr<ITfContext> old;
  old.Attach(choice_ctx_);
  choice_ctx_ = nullptr;
  const bool symbol = !dash_choices_;
  const HWND edit = choice_edit_;
  ComPtr<ITfRange> caret;
  caret.Attach(choice_caret_);
  choice_caret_ = nullptr;
  choice_edit_ = nullptr;
  choice_owner_ = nullptr;
  dash_choices_ = false;
  lookup_view_ = LookupView::kNone;
  lookup_code_.clear();
  lookup_page_ = {};
  ++choice_version_;
  candidate_version_ = 0;
  candidate_count_ = 0;
  if (symbol && edit)
    RemoveWindowSubclass(edit, ChoiceEditProc, reinterpret_cast<UINT_PTR>(this));
  CloseEmoji();
  candidate_wnd_.Hide();
  if (symbol && !choice_ctx_ && text_edit_context_ == old.Get()) UpdateTextEditSink(nullptr);
}

void CTextService::SelectChoice(int index, uint64_t version) {
  if (!choice_ctx_ || !version || version != candidate_version_) return;
  const bool dashes = dash_choices_;
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  if (version != candidate_version_) return;
  if (!dashes) {
    const bool same = SameSymbolTarget(context.Get());
    if (version != candidate_version_ || lookup_view_ != LookupView::kNone) return;
    if (index < 0 || index >= kSymbolMenuCount || !same) {
      DismissChoices();
    } else if (index == kSymbolLookupIndex) {
      lookup_view_ = LookupView::kSymbol;
      QueryLookup(0);
    } else {
      InsertSymbolText(context.Get(), version, kSymbolMenuChoices[index]);
    }
    return;
  }
  if (index < 0 || index >= ARRAYSIZE(kDashChoices) || context.Get() != choice_ctx_ ||
      IsSensitiveContext(context.Get())) {
    DismissChoices();
    return;
  }
  if (index == 0) {
    DismissChoices();  // The literal is already in the document.
    return;
  }
  const wchar_t* replacement = kDashChoices[index];
  constexpr LONG chars = 2;
  if (choice_caret_) {
    RunSyncEdit(context.Get(), client_id_, [&](TfEditCookie ec) {
      auto range = RangeBeforeCaret(context.Get(), ec, chars);
      LONG compare = 0;
      std::wstring text;
      if (!range || FAILED(range->CompareEnd(ec, choice_caret_, TF_ANCHOR_END, &compare)) ||
          compare != 0 || (dashes && (!ReadRangeText(ec, range.Get(), &text) || text != L"--")))
        return S_FALSE;
      const HRESULT hr = range->SetText(ec, 0, replacement,
                                        static_cast<LONG>(wcslen(replacement)));
      if (SUCCEEDED(hr) && SUCCEEDED(range->Collapse(ec, TF_ANCHOR_END))) {
        TF_SELECTION selection{};
        selection.range = range.Get();
        selection.style.ase = TF_AE_END;
        context->SetSelection(ec, 1, &selection);
      }
      return hr;
    });
  } else if (const HWND edit = FocusedClassicEdit(); edit && edit == choice_edit_) {
    DWORD caret = 0;
    std::wstring text;
    if (ReadClassicSuffix(edit, chars, &caret, &text) &&
        caret == choice_offset_ && (!dashes || text == L"--")) {
      SendMessageW(edit, EM_SETSEL, caret - chars, caret);
      if (GetFocus() == edit)
        SendMessageW(edit, EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(replacement));
    }
  }
  DismissChoices();
}

LRESULT CALLBACK CTextService::ChoiceEditProc(HWND edit, UINT msg, WPARAM wparam,
                                               LPARAM lparam, UINT_PTR, DWORD_PTR data) {
  auto* self = reinterpret_cast<CTextService*>(data);
  const auto invalidate = [&](const char* reason) {
    if (self->choice_edit_ != edit) return;
    ImeLog("symbol lookup classic invalidation message=0x%04x", msg);
    self->DismissChoices(reason);
  };
  // A classic Edit can receive programmatic edits and pointer navigation
  // outside TSF. Invalidate on mutation, even if the caret later returns to
  // the same offset. Never copy host text into the lookup model.
  switch (msg) {
    case WM_KILLFOCUS: case WM_NCDESTROY: case WM_ENABLE:
    case WM_STYLECHANGED: case EM_SETPASSWORDCHAR:
    case WM_SETTEXT: case EM_SETSEL: case EM_REPLACESEL: case EM_SETREADONLY:
    case EM_UNDO: case WM_UNDO: case WM_CLEAR: case WM_PASTE: case WM_CUT:
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_MBUTTONDOWN:
    case WM_RBUTTONDOWN: case WM_CHAR: case WM_SYSCHAR: case WM_IME_COMPOSITION:
      invalidate("classic-edit-change");
      break;
    case WM_KEYDOWN:
      if (wparam != VK_SHIFT && wparam != VK_LSHIFT && wparam != VK_RSHIFT)
        invalidate("classic-keydown");
      break;
  }
  return DefSubclassProc(edit, msg, wparam, lparam);
}

// InputScope.h defines this as an application-owned property, not an
// ITfProperty managed by the TIP. CUAS can reject GetProperty(E_FAIL) even
// for ordinary edit controls whose owner property reads as VT_EMPTY.
// Always read the exact anchor under an edit lock (the insertion lock at
// TSF commit). An unsupported property or explicit empty scope is normal;
// a failed read, ambiguous range, or unrecognized payload is not.
bool CTextService::SymbolScopeAllowed(ITfContext* context, TfEditCookie ec,
                                      ITfRange* caret) {
  ComPtr<ITfReadOnlyProperty> property;
  const HRESULT prop = context->GetAppProperty(kPropInputScope, property.GetAddressOf());
  if (prop == S_FALSE && !property) return true;
  if (prop != S_OK || !property) {
    ImeLog("symbol lookup scope property denied hr=0x%08lx", prop);
    return false;
  }
  VARIANT value{};
  const HRESULT hr = property->GetValue(ec, caret, &value);
  bool allowed = hr == S_OK && value.vt == VT_EMPTY;
  IUnknown* unknown = value.vt == VT_UNKNOWN ? value.punkVal :
                      value.vt == VT_DISPATCH ? value.pdispVal : nullptr;
  if (hr == S_OK && unknown) {
    ComPtr<ITfInputScope> scope;
    if (unknown->QueryInterface(IID_ITfInputScope,
                               reinterpret_cast<void**>(scope.GetAddressOf())) == S_OK && scope) {
      InputScope* scopes = nullptr;
      UINT count = 0;
      if (scope->GetInputScopes(&scopes, &count) == S_OK && (!count || scopes)) {
        allowed = true;
        for (UINT i = 0; i < count; ++i) {
          if (scopes[i] == IS_PASSWORD || scopes[i] == IS_NUMERIC_PASSWORD ||
              scopes[i] == IS_NUMERIC_PIN || scopes[i] == IS_ALPHANUMERIC_PIN ||
              scopes[i] == IS_ALPHANUMERIC_PIN_SET) {
            allowed = false;
            break;
          }
        }
      }
      CoTaskMemFree(scopes);
    }
  }
  if (!allowed) ImeLog("symbol lookup scope value denied hr=0x%08lx vt=%u", hr,
                       static_cast<unsigned>(value.vt));
  VariantClear(&value);
  return allowed;
}

// A classic Edit's HWND supplies the actual caret, but TSF still owns
// input-scope and read-only policy (for example, a native PIN control).
// A stale/missing TSF selection is not proof of an ordinary input scope.
bool CTextService::SymbolSelectionAllowed(ITfContext* context, TfClientId client) {
  const HRESULT hr = RunSyncEdit(context, client, TF_ES_READ, [&](TfEditCookie ec) {
    TF_STATUS status{};
    if (FAILED(context->GetStatus(&status)) || (status.dwDynamicFlags & TF_SD_READONLY) ||
        !SymbolKeyboardEnabled(context)) return S_FALSE;
    const auto caret = RangeBeforeCaret(context, ec, 0);
    return caret && SymbolScopeAllowed(context, ec, caret.Get()) ? S_OK : S_FALSE;
  });
  if (hr != S_OK) ImeLog("symbol lookup selection denied hr=0x%08lx", hr);
  return hr == S_OK;
}

bool CTextService::SameSymbolTarget(ITfContext* context) {
  const auto same = [&] {
    return context && context == choice_ctx_ && !dash_choices_ &&
           choice_generation_ == generation_ && choice_owner_ == GetFocus() &&
           !ascii_mode_ && !composition_ && !engine_composing_ && !pending_segment_token_;
  };
  const uint64_t version = choice_version_;
  if (!same() || !CanUseFocusedEditor(context) || version != choice_version_ || !same())
    return false;
  if (!choice_edit_) {
    // OnEndEdit normally invalidates the page immediately. Also compare the
    // current selection under a read lock in case a host omits that notice.
    const HRESULT hr = RunSyncEdit(context, client_id_, TF_ES_READ, [&](TfEditCookie ec) {
      TF_STATUS status{};
      if (!same() || version != choice_version_ || text_edit_context_ != context ||
          FAILED(context->GetStatus(&status)) || (status.dwDynamicFlags & TF_SD_READONLY) ||
          !SymbolKeyboardEnabled(context)) return S_FALSE;
      const auto range = RangeBeforeCaret(context, ec, 0);
      return range && SymbolScopeAllowed(context, ec, range.Get()) &&
             SameSymbolCaret(range.Get(), ec) ? S_OK : S_FALSE;
    });
    return hr == S_OK && version == choice_version_ && same();
  }
  if (!SymbolSelectionAllowed(context, client_id_) || version != choice_version_ || !same())
    return false;
  DWORD caret = 0;
  std::wstring unused;
  const HWND edit = choice_edit_;
  return edit == FocusedClassicEdit() && !(GetWindowLongPtrW(edit, GWL_STYLE) & ES_READONLY) &&
         ReadClassicSuffix(edit, 0, &caret, &unused) && same() &&
         edit == choice_edit_ && caret == choice_offset_;
}

bool CTextService::SameSymbolCaret(ITfRange* current, TfEditCookie ec) {
  ComPtr<ITfRange> saved(choice_caret_);
  LONG start = 0, end = 0;
  return current && saved &&
         SUCCEEDED(current->CompareStart(ec, saved.Get(), TF_ANCHOR_START, &start)) &&
         SUCCEEDED(current->CompareEnd(ec, saved.Get(), TF_ANCHOR_END, &end)) &&
         start == 0 && end == 0;
}

bool CTextService::InsertSymbolText(ITfContext* context, uint64_t version,
                                    const std::wstring& text) {
  if (!version || version != candidate_version_) return false;
  const bool valid = candidate_wnd_.visible() && !text.empty() && SameSymbolTarget(context);
  if (version != candidate_version_) return false;
  if (!valid) {
    DismissChoices();
    return false;
  }
  // Invalidate clicks before entering host code; there is no Rime commit (or
  // fallback edit) if the host refuses this one synchronous insertion.
  candidate_version_ = 0;
  const auto matches = [&] {
    return version == choice_version_ && context == choice_ctx_ &&
           choice_generation_ == generation_ && choice_owner_ == GetFocus() &&
           IsWindowEnabled(choice_owner_) &&
           GetAncestor(choice_owner_, GA_ROOT) == GetForegroundWindow() &&
           !ascii_mode_ && !composition_ && !engine_composing_ && !pending_segment_token_;
  };
  if (const HWND edit = choice_edit_) {
    const DWORD offset = choice_offset_;
    DWORD current_offset = 0;
    std::wstring unused;
    if (!matches() || !SymbolSelectionAllowed(context, client_id_) || !matches() ||
        edit != FocusedClassicEdit() || (GetWindowLongPtrW(edit, GWL_STYLE) & ES_READONLY) ||
        !ReadClassicSuffix(edit, 0, &current_offset, &unused) || current_offset != offset ||
        !matches()) {
      if (version == choice_version_) DismissChoices();
      return false;
    }
    // EM_REPLACESEL itself invalidates the anchor through the subclass.
    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
    DWORD current = 0;
    std::wstring actual;
    return ReadClassicSuffix(edit, static_cast<DWORD>(text.size()), &current, &actual) &&
           current == offset + text.size() && actual == text;
  }
  const HRESULT result = RunSyncEdit(context, client_id_, [&](TfEditCookie ec) {
    TF_STATUS status{};
    ComPtr<ITfContext> top;
    top.Attach(FocusedContext());
    if (!matches() || top.Get() != context || text_edit_context_ != context ||
        FAILED(context->GetStatus(&status)) || (status.dwDynamicFlags & TF_SD_READONLY) ||
        !SymbolKeyboardEnabled(context)) return S_FALSE;
    auto range = RangeBeforeCaret(context, ec, 0);
    if (!range || !SymbolScopeAllowed(context, ec, range.Get()) ||
        !SameSymbolCaret(range.Get(), ec) || !matches()) return S_FALSE;
    const HRESULT hr = range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    if (hr == S_OK && SUCCEEDED(range->Collapse(ec, TF_ANCHOR_END))) {
      TF_SELECTION selection{};
      selection.range = range.Get();
      selection.style.ase = TF_AE_END;
      context->SetSelection(ec, 1, &selection);
    }
    return hr;
  });
  if (version == choice_version_) DismissChoices();
  return result == S_OK;
}

void CTextService::QueryLookup(uint32_t page) {
  ComPtr<ITfContext> context(choice_ctx_);
  const uint64_t before = choice_version_;
  const bool valid = SameSymbolTarget(context.Get());
  if (before != choice_version_) return;
  if (!valid) { DismissChoices("query-before-target"); return; }
  const std::string code = lookup_code_;
  RimeEngine::Snapshot result;
  bool more = false;
  const bool ok = engine_.LookupOffline(autoime::LookupKind::kSymbol, code, page,
                                        &result.candidates, &more);
  if (before != choice_version_) return;
  const bool still_valid = SameSymbolTarget(context.Get());
  if (before != choice_version_) return;
  if (!still_valid) { DismissChoices("query-after-target"); return; }
  result.is_last_page = !more;
  result.page_no = static_cast<int>(page);
  lookup_status_ = !ok ? LookupStatus::kUnavailable
                      : code.empty() ? LookupStatus::kEmpty
                      : result.candidates.empty() ? LookupStatus::kNoMatch : LookupStatus::kResults;
  if (lookup_status_ != LookupStatus::kResults) result.candidates.clear();
  lookup_page_ = std::move(result);
  DrawLookup();
}

void CTextService::DrawLookup() {
  if (!choice_ctx_) return;
  ComPtr<ITfContext> context(choice_ctx_);
  lookup_page_.version = ++choice_version_;
  std::wstring title = L"符号检索　";
  switch (lookup_status_) {
    case LookupStatus::kEmpty:
      title += L"输入名称码（dunhao、jifen）或分类码（bd、sx）";
      break;
    case LookupStatus::kInvalid: title += L"非法输入（退格撤销、Delete 清空）"; break;
    case LookupStatus::kNoMatch: title += L"未命中　"; break;
    case LookupStatus::kUnavailable: title += L"离线资源不可用　"; break;
    case LookupStatus::kResults:
      title += L"第 " + std::to_wstring(lookup_page_.page_no + 1) + L" 页　";
      break;
  }
  if (!lookup_code_.empty() && lookup_status_ != LookupStatus::kInvalid) {
    const auto begin = lookup_code_.size() > 24 ? lookup_code_.end() - 24 : lookup_code_.begin();
    if (begin != lookup_code_.begin()) title += L"…";
    title.append(begin, lookup_code_.end());
    if (lookup_status_ == LookupStatus::kResults) title += L"　↑↓ · PgUp/PgDn · Enter";
  }
  lookup_page_.preedit_utf16 = std::move(title);
  const auto snapshot = lookup_page_;
  ShowCandidatePage(context.Get(), snapshot, CandidateWindow::PageStyle::kLookup);
}

bool CTextService::LookupKey(ITfContext* context, const KeyEvent& key, bool apply) {
  if (key.vk < lookup_confirm_keys_.size() && lookup_confirm_keys_.test(key.vk)) {
    if (key.repeat) return true;
    if (apply) lookup_confirm_keys_.reset(key.vk);
  }
  if (!choice_ctx_ || dash_choices_) return false;
  if (!candidate_wnd_.visible() || !candidate_version_) {
    if (candidate_version_) DismissChoices("key-page-hidden");
    return false;
  }
  // Let Shift reach the existing mode toggle; a Shift+letter is a single
  // query character (case distinguishes stock symbol categories).
  if (key.vk == VK_SHIFT) return false;
  if (context != choice_ctx_ || choice_generation_ != generation_ || choice_owner_ != GetFocus()) {
    DismissChoices("key-editor-changed");
    return false;
  }
  if (key.mods.ctrl || key.mods.alt || key.mods.win) {
    DismissChoices("key-shortcut");
    return false;
  }
  // Treat Num Lock digits as query characters too; keypad navigation arrives
  // as the corresponding navigation VK and is left unchanged.
  const uint64_t before = choice_version_;
  const bool valid = SameSymbolTarget(context);
  if (before != choice_version_) return false;
  if (!valid) { DismissChoices("key-target"); return false; }
  const int sym = lookup_view_ != LookupView::kNone &&
                          key.vk >= VK_NUMPAD0 && key.vk <= VK_NUMPAD9
                      ? '0' + static_cast<int>(key.vk - VK_NUMPAD0)
                      : KeysymForVk(key.vk, key.mods.shift);
  if (lookup_view_ == LookupView::kNone) {
    // Let the existing bare-F2 handler replace this menu with the emoji picker.
    if (key.vk == VK_F2 && !key.mods.shift) return false;
    if (sym == 0xff1b || (sym >= '1' && sym < '1' + kSymbolMenuCount)) {
      if (apply) {
        if (sym == 0xff1b) DismissChoices();
        else if (!key.repeat) {
          lookup_confirm_keys_.set(key.vk);
          SelectChoice(sym - '1', candidate_version_);
        }
      }
      return true;
    }
    DismissChoices();
    return false;
  }
  const bool is_printable = sym >= 0x20 && sym <= 0x7e;
  if (!is_printable && (key.mods.shift ||
      (key.vk != VK_ESCAPE && key.vk != VK_BACK && key.vk != VK_DELETE &&
       key.vk != VK_PRIOR && key.vk != VK_NEXT && key.vk != VK_RETURN &&
       key.vk != VK_UP && key.vk != VK_DOWN))) {
    DismissChoices();
    return false;
  }
  if (key.mods.shift) router_.ObserveExternalChord();
  if (!apply) return true;
  if (key.vk == VK_ESCAPE) {
    DismissChoices();
  } else if (key.vk == VK_RETURN) {
    if (!key.repeat) {
      lookup_confirm_keys_.set(key.vk);
      ConfirmLookup(lookup_page_.highlighted, lookup_page_.version);
    }
  } else if (key.vk == VK_BACK || key.vk == VK_DELETE) {
    if (key.vk == VK_DELETE) lookup_code_.clear();
    else if (lookup_status_ != LookupStatus::kInvalid && !lookup_code_.empty()) lookup_code_.pop_back();
    QueryLookup(0);
  } else if (is_printable) {
    auto code = lookup_code_ + static_cast<char>(sym);
    if (!autoime::IsOfflineLookupCode(autoime::LookupKind::kSymbol, code)) {
      lookup_page_ = {};
      lookup_status_ = LookupStatus::kInvalid;
      DrawLookup();
    } else {
      lookup_code_ = std::move(code);
      QueryLookup(0);
    }
  } else if (lookup_status_ == LookupStatus::kResults) {
    if (key.vk == VK_PRIOR && lookup_page_.page_no > 0) QueryLookup(lookup_page_.page_no - 1);
    else if (key.vk == VK_NEXT && !lookup_page_.is_last_page) QueryLookup(lookup_page_.page_no + 1);
    else if (key.vk == VK_UP || key.vk == VK_DOWN) {
      const int next = std::clamp(lookup_page_.highlighted + (key.vk == VK_UP ? -1 : 1), 0,
                                  static_cast<int>(lookup_page_.candidates.size()) - 1);
      if (next != lookup_page_.highlighted) {
        lookup_page_.highlighted = next;
        DrawLookup();
      }
    }
  }
  return true;
}

void CTextService::ConfirmLookup(int index, uint64_t version) {
  if (lookup_status_ != LookupStatus::kResults || version != lookup_page_.version ||
      !AcceptCandidateClick(version, candidate_version_, index, candidate_count_) ||
      static_cast<size_t>(index) >= lookup_page_.candidates.size()) return;
  ComPtr<ITfContext> context(choice_ctx_);
  const bool valid = SameSymbolTarget(context.Get());
  if (version != candidate_version_) return;
  if (!valid) { DismissChoices(); return; }
  std::vector<std::wstring> fresh;
  bool more = false;
  const bool ok = engine_.LookupOffline(autoime::LookupKind::kSymbol, lookup_code_,
                                        lookup_page_.page_no, &fresh, &more);
  if (context.Get() != choice_ctx_ || version != candidate_version_) return;
  if (!ok || fresh != lookup_page_.candidates || more == lookup_page_.is_last_page) {
    lookup_page_ = {};
    lookup_status_ = LookupStatus::kUnavailable;
    DrawLookup();
    return;
  }
  if (InsertSymbolText(context.Get(), version, fresh[index]))
    diag::Event("offline_lookup", "confirmed");
}

void CTextService::ObserveChoiceKey(ITfContext* context, const KeyEvent& key) {
  if (context != current_ctx_) programmer_flag_ = false;
  if (!choice_ctx_ && !programmer_flag_) return;
  if (key.vk == VK_SHIFT) return;
  const int keysym = KeysymForVk(key.vk, key.mods.shift);
  const bool shortcut = key.mods.ctrl || key.mods.alt || key.mods.win;
  if (choice_ctx_ == context && !shortcut && IsSupplementalKey(keysym)) return;
  const bool starts_flag = choice_ctx_ == context && dash_choices_ &&
                           IsFlagCharacter(keysym);
  programmer_flag_ = !shortcut && ProgrammerMode() && IsFlagCharacter(keysym) &&
                     (programmer_flag_ || starts_flag) &&
                     IsFlagCharacter(CharacterBeforeCaret());
  DismissChoices();
}

UINT CTextService::ShowLangBarMenu(POINT point, HMENU menu) {
  // The modal menu pumps messages. Keep this service alive if TSF deactivates
  // it while the menu is open.
  ComPtr<CTextService> lifetime(this);
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  if (!context || IsSensitiveContext(context.Get())) return 0;
  ComPtr<ITfContextView> view;
  HWND owner = nullptr;
  if (SUCCEEDED(context->GetActiveView(view.GetAddressOf())) && view)
    view->GetWnd(&owner);
  if (!owner) owner = GetFocus();
  if (!owner || !IsWindow(owner)) return 0;
  const HWND before = GetFocus();
  const uint64_t generation = generation_;
  // Host the popup on the active input view. Activating the separate engine
  // window here would replace the editor's context with a non-text window.
  const UINT picked = TrackPopupMenuEx(
      menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
      point.x, point.y, owner, nullptr);
  ComPtr<ITfContext> current;
  current.Attach(FocusedContext());
  const bool same = generation_ == generation && context.Get() == current.Get();
  ImeLog("langbar menu closed context_kept=%d keyboard_focus_kept=%d",
         same, GetFocus() == before);
  return same ? picked : 0;
}

void CTextService::CancelComposition() {
  AbortSegmentCommit();
  DismissChoices();
  programmer_flag_ = false;
  if (rime_session_) engine_.ClearComposition(rime_session_);
  engine_composing_ = false;
  candidate_wnd_.Hide();
  if (composition_) {
    ITfContext* ctx = active_ctx_ ? active_ctx_ : current_ctx_;
    if (ctx) RestoreComposition(ctx);
  }
  diag::Event("composition", "cancel");
}

// Measures the composition range extent in screen coordinates. The work must
// happen inside the synchronous read session (the edit cookie is only valid
// during DoEditSession).
bool CTextService::CanUseFocusedEditor(ITfContext* context) {
  if (!context || !GetFocus() || !IsWindowEnabled(GetFocus()) ||
      GetAncestor(GetFocus(), GA_ROOT) != GetForegroundWindow() ||
      IsSensitiveContext(context))
    return false;
  const HWND classic = FocusedClassicEdit();
  if (classic && (GetWindowLongPtrW(classic, GWL_STYLE) & ES_READONLY)) return false;
  TF_STATUS status{};
  ComPtr<ITfContext> focused;
  focused.Attach(FocusedContext());
  return focused.Get() == context && SUCCEEDED(context->GetStatus(&status)) &&
         !(status.dwDynamicFlags & TF_SD_READONLY);
}

bool CTextService::OpenEmoji(ITfContext* context) {
  if (candidate_wnd_.emoji().visible() || !CanUseFocusedEditor(context)) return false;
  if (choice_ctx_ && !dash_choices_) DismissChoices();
  CloseEmoji();
  const bool composing = composition_ && active_ctx_ == context;
  if (composition_ && !composing) return false;
  emoji_classic_edit_ = FocusedClassicEdit();
  if (emoji_classic_edit_) {
    SendMessageW(emoji_classic_edit_, EM_GETSEL,
                 reinterpret_cast<WPARAM>(&emoji_start_),
                 reinterpret_cast<LPARAM>(&emoji_end_));
  }
  RECT caret{};
  ComPtr<ITfContextView> view;
  context->GetActiveView(view.GetAddressOf());
  const HRESULT read = RunSyncEdit(context, client_id_, TF_ES_READ, [&](TfEditCookie ec) {
    TF_SELECTION selection{};
    ULONG count = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &count)) ||
        !count || !selection.range) return E_FAIL;
    ComPtr<ITfRange> range;
    range.Attach(selection.range);
    const HRESULT clone = range->Clone(&emoji_selection_);
    BOOL clipped = FALSE;
    if (view) view->GetTextExt(ec, range.Get(), &caret, &clipped);
    return clone;
  });
  if (read != S_OK && !emoji_classic_edit_) { CloseEmoji(); return false; }
  if (IsRectEmpty(&caret) && caret.left == 0 && caret.top == 0) {
    POINT pt{};
    GetCaretPos(&pt);
    ClientToScreen(GetFocus(), &pt);
    caret = {pt.x, pt.y, pt.x + 1, pt.y + 20};
  }
  UpdateTextEditSink(context);
  emoji_context_ = context;
  emoji_context_->AddRef();
  emoji_owner_ = GetFocus();
  emoji_generation_ = generation_;
  emoji_candidate_version_ = composing ? candidate_version_ : 0;
  if (!candidate_wnd_.OpenEmoji(emoji_owner_, caret, settings_.Get().emoji_favorites)) {
    CloseEmoji(true);
    return false;
  }
  return true;
}

void CTextService::CloseEmoji(bool restore_candidate) {
  ComPtr<ITfContext> saved;
  saved.Attach(emoji_context_);
  emoji_context_ = nullptr;
  candidate_wnd_.CloseEmoji(restore_candidate && saved && emoji_owner_ == GetFocus());
  if (emoji_selection_) { emoji_selection_->Release(); emoji_selection_ = nullptr; }
  emoji_owner_ = nullptr;
  emoji_classic_edit_ = nullptr;
  emoji_generation_ = 0;
  emoji_candidate_version_ = 0;
}

bool CTextService::SameEmojiSelection(TfEditCookie ec) {
  if (!emoji_selection_ || !emoji_context_) return false;
  TF_SELECTION selection{};
  ULONG count = 0;
  if (FAILED(emoji_context_->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &count)) ||
      !count || !selection.range) return false;
  ComPtr<ITfRange> range;
  range.Attach(selection.range);
  LONG start = 0;
  LONG end = 0;
  return SUCCEEDED(range->CompareStart(ec, emoji_selection_, TF_ANCHOR_START, &start)) &&
         SUCCEEDED(range->CompareEnd(ec, emoji_selection_, TF_ANCHOR_END, &end)) &&
         start == 0 && end == 0;
}

bool CTextService::EmojiKey(ITfContext* context, const KeyEvent& key, bool apply) {
  if (key.vk == VK_RETURN && emoji_confirm_key_) {
    if (key.repeat) return true;
    if (apply) emoji_confirm_key_ = false;
  }
  if ((key.vk == VK_F1 || key.vk == VK_F2) && key.mods.ctrl && key.mods.shift &&
      !key.mods.alt && !key.mods.win) {
    const int index = static_cast<int>(settings_.Get().emoji_shortcut) - 1;
    if (index >= 0 && key.vk == kEmojiKeys[index].uVKey && CanUseFocusedEditor(context)) {
      router_.ObserveExternalChord();
      return !apply || key.repeat || candidate_wnd_.emoji().visible() || OpenEmoji(context);
    }
  }
  auto& emoji = candidate_wnd_.emoji();
  const bool expanded = emoji.visible();
  if (expanded && (emoji_context_ != context || emoji_generation_ != generation_ ||
                   emoji_owner_ != GetFocus())) {
    if (apply) CloseEmoji();
    return false;
  }
  const bool bare = !key.mods.shift && !key.mods.ctrl && !key.mods.alt && !key.mods.win;
  if (bare) {
    const bool current_page = candidate_wnd_.visible() && candidate_version_ != 0 &&
                              candidate_generation_ == generation_;
    if (key.vk == VK_F2 && (expanded || (current_page && CanUseFocusedEditor(context)))) {
      if (!apply || key.repeat) return true;
      if (!expanded) return OpenEmoji(context);
      CloseEmoji(true);
      return true;
    }
    if (!expanded && key.vk == VK_F1 && current_page && candidate_wnd_.can_segment() &&
        composition_ && active_ctx_ == context && !ascii_mode_ && !IsSensitiveContext(context)) {
      if (apply && !key.repeat) ToggleSegmentAt(candidate_version_);
      return true;
    }
  }
  if (!expanded) return false;
  const bool handled = emoji.HandleKey(key, apply);
  if (handled && key.mods.shift) router_.ObserveExternalChord();
  if (handled && apply && key.vk == VK_RETURN) emoji_confirm_key_ = true;
  return handled;
}

void CTextService::SubmitEmoji(std::wstring text) {
  ComPtr<ITfContext> context(emoji_context_);
  if (!context || emoji_generation_ != generation_ || emoji_owner_ != GetFocus() ||
      !CanUseFocusedEditor(context.Get())) {
    CloseEmoji();
    return;
  }
  bool same = false;
  const HWND classic = emoji_classic_edit_;
  if (classic && classic == FocusedClassicEdit()) {
    DWORD start = 0, end = 0;
    SendMessageW(classic, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                 reinterpret_cast<LPARAM>(&end));
    same = start == emoji_start_ && end == emoji_end_;
  } else if (!classic) {
    same = RunSyncEdit(context.Get(), client_id_, TF_ES_READ, [&](TfEditCookie ec) {
      return SameEmojiSelection(ec) ? S_OK : S_FALSE;
    }) == S_OK;
  }
  if (!same) {
    CloseEmoji();
    return;
  }
  if (composition_) {
    RimeEngine::Snapshot page;
    const uint64_t expected = emoji_candidate_version_;
    const bool complete = expected && active_ctx_ == context.Get() &&
        engine_.GetContext(rime_session_, &page) && page.version == expected &&
        !page.segment_local && page.highlighted >= 0 &&
        static_cast<size_t>(page.highlighted) < page.candidates.size();
    CloseEmoji();
    if (!complete || !ApplySelectedCandidate(page.highlighted, page.version, text)) {
      RefreshCandidateWindow(context.Get());
      ShowModeHint(context.Get(), L"请先完成选字");
    }
  } else if (classic) {
    CloseEmoji();
    DismissEnglishPage();
    DismissChoices();
    SendMessageW(classic, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
  } else {
    RunSyncEdit(context.Get(), client_id_, [&](TfEditCookie ec) {
      if (!SameEmojiSelection(ec)) return E_ABORT;
      CloseEmoji();
      DismissEnglishPage();
      DismissChoices();
      return FinalizeComposition(context.Get(), text, &ec);
    });
    CloseEmoji();
  }
}

void CTextService::RefreshCandidateWindow(ITfContext* pic) {
  if (!pic || candidate_wnd_.emoji().visible()) return;
  RimeEngine::Snapshot snap;
  const bool have_composition =
      engine_.GetContext(rime_session_, &snap) && !snap.candidates.empty();
  if (!have_composition) {
    candidate_wnd_.Hide();
    return;
  }
  ShowCandidatePage(pic, snap);
}

void CTextService::ShowCandidatePage(ITfContext* pic, const RimeEngine::Snapshot& snap,
                                    CandidateWindow::PageStyle style) {
  if (candidate_wnd_.emoji().visible()) return;
  RECT caret = {0, 0, 0, 0};
  ITfContextView* view = nullptr;
  if (SUCCEEDED(pic->GetActiveView(&view)) && view) {
    RunSyncEdit(pic, client_id_, TF_ES_READ,
        [&](TfEditCookie ec) -> HRESULT {
          ComPtr<ITfRange> range;
          if (composition_) composition_->GetRange(range.GetAddressOf());
          else range = RangeBeforeCaret(pic, ec, 0);
          if (!range) return S_FALSE;
          BOOL clipped = FALSE;
          const HRESULT hr_ext =
              view->GetTextExt(ec, range.Get(), &caret, &clipped);
          ImeLog("GetTextExt hr=0x%08lx clipped=%d rect=(%ld,%ld,%ld,%ld)",
                 static_cast<unsigned long>(hr_ext), clipped ? 1 : 0,
                 static_cast<long>(caret.left), static_cast<long>(caret.top),
                 static_cast<long>(caret.right),
                 static_cast<long>(caret.bottom));
          return S_OK;
        });
    view->Release();
  }
  if (caret.left == 0 && caret.top == 0 && caret.right == 0 &&
      caret.bottom == 0) {
    // fallback: the host application's caret rectangle (client coords of the
    // focused window -> screen)
    GUITHREADINFO gi{};
    gi.cbSize = sizeof(gi);
    if (GetGUIThreadInfo(GetCurrentThreadId(), &gi) && gi.hwndCaret) {
      caret = gi.rcCaret;
      POINT tl{caret.left, caret.top};
      ClientToScreen(gi.hwndCaret, &tl);
      POINT br{caret.right, caret.bottom};
      ClientToScreen(gi.hwndCaret, &br);
      caret.left = tl.x;
      caret.top = tl.y;
      caret.right = br.x;
      caret.bottom = br.y;
      ImeLog("caret fallback via GUITHREADINFO");
    } else {
      ImeLog("caret fallback unavailable (no hwndCaret)");
    }
  }
  const HWND focus_wnd = GetFocus();
  const bool symbol = style != CandidateWindow::PageStyle::kEngine;
  const auto same = [&] {
    return pic == choice_ctx_ && generation_ == choice_generation_ &&
           GetFocus() == choice_owner_ && snap.version == choice_version_;
  };
  if (symbol && !same()) return;
  const bool new_lookup_page = style == CandidateWindow::PageStyle::kLookup &&
                               snap.version != candidate_version_;
  candidate_version_ = 0;
  candidate_count_ = 0;
  if (candidate_wnd_.EnsureCreated(focus_wnd)) {
    if (symbol && !same()) return;
    candidate_wnd_.Show(snap, caret, style);
  } else {
    candidate_wnd_.Hide();
  }
  if (symbol && !same()) return;
  if (!candidate_wnd_.visible()) {
    if (symbol) DismissChoices("show-failed");
    return;
  }
  candidate_version_ = snap.version;
  candidate_generation_ = generation_;
  candidate_count_ = snap.candidates.size();
  if (new_lookup_page) {
    ImeLog("symbol lookup show stage=%d status=%d items=%zu page=%d",
           static_cast<int>(lookup_view_), static_cast<int>(lookup_status_),
           candidate_count_, snap.page_no);
  } else if (style == CandidateWindow::PageStyle::kSymbolMenu) {
    const auto& items = candidate_wnd_.layout().items;
    if (items.size() == kSymbolMenuCount) {
      const RECT& slot = items[kSymbolLookupIndex];
      ImeLog("symbol menu items=%zu lookup_center=(%ld,%ld)", items.size(),
             slot.left + (slot.right - slot.left) / 2,
             slot.top + (slot.bottom - slot.top) / 2);
    }
  }
}

void CTextService::SelectCandidate(int page_index, uint64_t version) {
  if (!english_prefix_.empty()) {
    SelectEnglishCandidate(page_index, version);
    return;
  }
  // PLAN-078 T-06: the same geometry that drew the page decides the index, and
  // a click from an older page version or an out-of-page index is ignored.
  if ((!composition_ && !choice_ctx_) ||
      (composition_ && (candidate_generation_ != generation_ || IsSensitiveContext(active_ctx_))) ||
      !AcceptCandidateClick(version, candidate_version_, page_index,
                            candidate_count_)) {
    diag::Event("candidate", "stale_click");
    return;
  }
  if (choice_ctx_) {
    if (lookup_view_ != LookupView::kNone) ConfirmLookup(page_index, version);
    else SelectChoice(page_index, version);
    return;
  }
  ApplySelectedCandidate(page_index, version);
}

void CTextService::ToggleSegmentAt(uint64_t version) {
  if (!composition_ || !active_ctx_ || !rime_session_ || ascii_mode_ ||
      IsSensitiveContext(active_ctx_) || candidate_generation_ != generation_ ||
      version == 0 || version != candidate_version_ ||
      !engine_.ToggleSegment(rime_session_, version)) {
    return;
  }
  RimeEngine::Snapshot snap;
  if (engine_.GetContext(rime_session_, &snap)) {
    engine_composing_ = snap.is_composing || !snap.candidates.empty();
    ApplyCompositionState(active_ctx_, false, {}, snap);
  }
}

// A digit selects by its position on the visible candidate page. The phrase
// manager also uses unmodified Enter to confirm the highlighted candidate.
bool CTextService::TrySelectCandidateByKey(int keysym, int rime_modifiers) {
  const bool confirm = keysym == 0xff0d && rime_modifiers == 0 &&
                       IsPhraseManagerHost();
  if (!rime_session_ || rime_modifiers != 0 ||
      (!confirm && (keysym < '1' || keysym > '9')))
    return false;
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap) || snap.candidates.empty()) {
    return false;
  }
  const int index = confirm ? snap.highlighted
                            : CandidateDigitIndex(keysym, snap.candidates.size());
  if (index < 0 || static_cast<size_t>(index) >= snap.candidates.size())
    return false;
  candidate_version_ = snap.version;
  candidate_count_ = snap.candidates.size();
  ApplySelectedCandidate(index, snap.version);
  return true;
}

bool CTextService::ApplySelectedCandidate(int page_index, uint64_t version,
                                          const std::wstring& suffix) {
  if (!EnsureEngine()) return false;
  if (!engine_.SelectCandidateOnPage(rime_session_,
                                     static_cast<size_t>(page_index), version, !suffix.empty())) {
    diag::Event("candidate", "select_failed");
    return false;
  }
  bool has_commit = false;
  uint64_t segment_token = 0;
  const std::string commit = engine_.TakeCommit(rime_session_, &has_commit,
                                               nullptr, &segment_token);
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap)) {
    snap = RimeEngine::Snapshot{};
  }
  engine_composing_ = snap.is_composing || !snap.candidates.empty();
  bool disabled = false;
  engine_.GetStatus(rime_session_, &ascii_mode_, &disabled);
  ITfContext* ctx = active_ctx_ ? active_ctx_ : current_ctx_;
  ApplyCompositionState(ctx, has_commit, commit, snap, segment_token, suffix);
  return true;
}

HRESULT CTextService::UpdateCompositionText(
    ITfContext* pic, const RimeEngine::Snapshot& snap) {
  const std::wstring text =
      snap.preedit_utf16.empty() ? autoime::Utf8ToUtf16(snap.preedit_utf8)
                                 : snap.preedit_utf16;
  composition_text_ = text;
  const int length = static_cast<int>(text.size());
  int cursor = snap.preedit_cursor;
  if (cursor < 0) cursor = 0;
  if (cursor > length) cursor = length;
  int sel_start = snap.preedit_sel_start;
  int sel_end = snap.preedit_sel_end;
  if (sel_start < 0) sel_start = 0;
  if (sel_end < sel_start) sel_end = sel_start;
  if (sel_end > length) sel_end = length;
  if (sel_end <= sel_start) sel_start = sel_end = cursor;
  return RunSyncEdit(pic, client_id_, [&](TfEditCookie ec) -> HRESULT {
    if (!composition_) return E_FAIL;
    ITfRange* range = nullptr;
    if (FAILED(composition_->GetRange(&range))) return E_FAIL;
    const HRESULT hr = range->SetText(ec, 0, text.c_str(),
                                      static_cast<LONG>(text.size()));
    if (SUCCEEDED(hr)) {
      // The caret/selection follows the ENGINE pre-edit position (Design 05
      // sections 3/4.2), not always the composition end.
      ITfRange* caret = nullptr;
      if (SUCCEEDED(range->Clone(&caret)) && caret) {
        caret->Collapse(ec, TF_ANCHOR_START);
        LONG moved = 0;
        caret->ShiftEnd(ec, sel_end, &moved, nullptr);
        if (sel_end > sel_start) {
          ITfRange* anchor = nullptr;
          if (SUCCEEDED(range->Clone(&anchor)) && anchor) {
            anchor->Collapse(ec, TF_ANCHOR_START);
            LONG moved_start = 0;
            anchor->ShiftEnd(ec, sel_start, &moved_start, nullptr);
            caret->ShiftStartToRange(ec, anchor, TF_ANCHOR_START);
            anchor->Release();
          }
        } else {
          caret->Collapse(ec, TF_ANCHOR_END);
        }
        TF_SELECTION selection{};
        selection.range = caret;
        selection.style.ase = TF_AE_END;
        selection.style.fInterimChar = FALSE;
        if (FAILED(pic->SetSelection(ec, 1, &selection)))
          caret->Release();
      }
    }
    range->Release();
    return hr;
  });
}

void CTextService::ReleaseOrigin() {
  if (origin_.range) {
    origin_.range->Release();
    origin_.range = nullptr;
  }
  origin_.text.clear();
  origin_.had_selection = false;
}

// Opens the composition over the CURRENT SELECTION (covers both the caret
// case and the "selected text to replace" case). Before the composition can
// replace anything, the selection range and its text are cloned into origin_
// so a cancel restores them exactly (PLAN-070 T-02).
bool CTextService::EnsureComposition(ITfContext* pic) {
  if (composition_) {
    if (active_ctx_ == pic) return true;
    ITfContext* previous = active_ctx_ ? active_ctx_ : pic;
    if (previous) {
      previous->AddRef();
      RestoreComposition(previous);
      previous->Release();
    }
    if (composition_) return false;  // restore failed: never cross-write
  }
  HRESULT hr = RunSyncEdit(pic, client_id_, [&](TfEditCookie ec) -> HRESULT {
    ITfRange* range = nullptr;
    TF_SELECTION sel{};
    ULONG fetched = 0;
    if (SUCCEEDED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel,
                                    &fetched)) &&
        fetched > 0 && sel.range) {
      range = sel.range;  // the selection range (collapsed or not)
    } else {
      ITfInsertAtSelection* insert_at_selection = nullptr;
      if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection,
                                     reinterpret_cast<void**>(
                                         &insert_at_selection))))
        return E_FAIL;
      const HRESULT hr_ins = insert_at_selection->InsertTextAtSelection(
          ec, 0, L"", 0, &range);
      insert_at_selection->Release();
      if (FAILED(hr_ins)) return hr_ins;
    }
    // Snapshot the origin BEFORE the composition replaces it.
    BOOL empty = TRUE;
    const bool have_empty_flag = SUCCEEDED(range->IsEmpty(ec, &empty));
    std::wstring original;
    const bool text_ok = ReadRangeText(ec, range, &original);
    ITfRange* origin_clone = nullptr;
    const bool clone_ok =
        SUCCEEDED(range->Clone(&origin_clone)) && origin_clone != nullptr;
    if (!text_ok || !clone_ok) {
      if (origin_clone) origin_clone->Release();
      range->Release();
      return E_FAIL;  // no reversible origin: do not replace the document
    }
    ITfContextComposition* context_composition = nullptr;
    if (FAILED(pic->QueryInterface(IID_ITfContextComposition,
                                   reinterpret_cast<void**>(
                                       &context_composition)))) {
      origin_clone->Release();
      range->Release();
      return E_FAIL;
    }
    const HRESULT hr_start = context_composition->StartComposition(
        ec, range, static_cast<ITfCompositionSink*>(this), &composition_);
    context_composition->Release();
    range->Release();
    if (SUCCEEDED(hr_start) && composition_) {
      ReleaseOrigin();
      origin_.range = origin_clone;
      origin_.text = original;
      origin_.had_selection = have_empty_flag ? (empty == FALSE) : false;
      active_ctx_ = pic;
      active_ctx_->AddRef();
      ImeLog("StartComposition ok comp=%p", (void*)composition_);
    } else {
      origin_clone->Release();
      ImeLog("StartComposition FAILED hr=0x%08lx",
             static_cast<unsigned long>(hr_start));
    }
    return hr_start;
  });
  if (FAILED(hr))
    ImeLog("StartComposition session failed hr=0x%08lx",
           static_cast<unsigned long>(hr));
  return SUCCEEDED(hr) && composition_ != nullptr;
}

HRESULT CTextService::FinalizeComposition(ITfContext* pic,
                                          const std::wstring& text,
                                          const TfEditCookie* cookie) {
  candidate_wnd_.Hide();
  auto edit = [&](std::function<HRESULT(TfEditCookie)> task) {
    return cookie ? task(*cookie) : RunSyncEdit(pic, client_id_, std::move(task));
  };
  if (!composition_) {
    // No open composition (e.g. Rime committed without composing): insert.
    // PLAN-078 follow-up: keep the caret AFTER the inserted text. Leaving the
    // selection where it was put the caret left of a committed symbol.
    return edit([&](TfEditCookie ec) -> HRESULT {
      ITfInsertAtSelection* insert_at_selection = nullptr;
      if (FAILED(pic->QueryInterface(IID_ITfInsertAtSelection,
                                     reinterpret_cast<void**>(
                                         &insert_at_selection))))
        return E_FAIL;
      ITfRange* range = nullptr;
      const HRESULT hr = insert_at_selection->InsertTextAtSelection(
          ec, 0, text.c_str(), static_cast<LONG>(text.size()), &range);
      if (SUCCEEDED(hr) && range) {
        range->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION sel{};
        sel.range = range;
        sel.style.ase = TF_AE_END;
        sel.style.fInterimChar = FALSE;
        pic->SetSelection(ec, 1, &sel);
        range->Release();
      }
      insert_at_selection->Release();
      return hr;
    });
  }
  ITfComposition* comp = composition_;
  ITfContext* ctx = active_ctx_;
  const uint64_t gen = generation_;
  const bool require_end = pending_segment_token_ != 0;
  bool ended = false;
  const HRESULT hr = edit([&](TfEditCookie ec) {
    if (gen != generation_) return E_ABORT;
    ITfRange* range = nullptr;
    if (FAILED(comp->GetRange(&range))) return E_FAIL;
    const HRESULT hr_set = range->SetText(ec, 0, text.c_str(),
                                          static_cast<LONG>(text.size()));
    if (SUCCEEDED(hr_set)) {
      // park the caret AFTER the committed text
      range->Collapse(ec, TF_ANCHOR_END);
      TF_SELECTION sel{};
      sel.range = range;
      sel.style.ase = TF_AE_END;
      sel.style.fInterimChar = FALSE;
      pic->SetSelection(ec, 1, &sel);
      const HRESULT end = comp->EndComposition(ec);
      if (require_end && FAILED(end)) {
        range->Release();
        return end;
      }
      ended = true;
    }
    range->Release();
    return hr_set;
  });
  if (ended) {
    composition_ = nullptr;
    active_ctx_ = nullptr;
    composition_text_.clear();
    if (ctx) ctx->Release();
    comp->Release();
    ReleaseOrigin();
    diag::Event("composition", "commit");
  } else {
    // Host refused/locked the write: keep the composition and its origin so
    // nothing is silently rewritten; a later cancel can still restore.
    diag::Failure("commit", hr);
  }
  return hr;
}

void CTextService::AbortSegmentCommit() {
  const uint64_t token = pending_segment_token_;
  pending_segment_token_ = 0;
  if (token && rime_session_) engine_.ConfirmCommit(rime_session_, token, false);
}

void CTextService::ApplySegmentCommit(ITfContext* pic, std::wstring text,
                                     uint64_t token) {
  AbortSegmentCommit();
  const uintptr_t session = rime_session_;
  if (!composition_ || !pic || pic != active_ctx_ || text.empty()) {
    if (session) engine_.ConfirmCommit(session, token, false);
    return;
  }
  const uint64_t generation = generation_;
  const ULONGLONG deadline = GetTickCount64() + 30000;
  pending_segment_token_ = token;
  const HRESULT sync = FinalizeComposition(pic, text);
  if (pending_segment_token_ != token) return;
  if (sync != TF_E_SYNCHRONOUS || generation != generation_ || session != rime_session_) {
    pending_segment_token_ = 0;
    const bool accepted = sync == S_OK && generation == generation_ && session == rime_session_;
    engine_.ConfirmCommit(session, token, accepted);
    if (!accepted && pic == active_ctx_) RestoreComposition(pic);
    return;
  }

  ComPtr<CTextService> self(this);
  ComPtr<ITfContext> context(pic);
  auto* edit = new (std::nothrow) SyncEditSession(
      [self, context, text = std::move(text), generation, session, token, deadline](TfEditCookie cookie) {
        if (self->pending_segment_token_ != token || self->generation_ != generation ||
            self->rime_session_ != session || self->active_ctx_ != context.Get() ||
            !self->composition_) return E_ABORT;
        if (GetTickCount64() >= deadline) {
          self->AbortSegmentCommit();
          self->RestoreComposition(context.Get(), &cookie);
          return E_ABORT;
        }
        const HRESULT result = self->FinalizeComposition(context.Get(), text, &cookie);
        if (self->pending_segment_token_ == token) {
          self->pending_segment_token_ = 0;
          const bool accepted = result == S_OK && self->generation_ == generation;
          self->engine_.ConfirmCommit(session, token, accepted);
          if (!accepted && self->active_ctx_ == context.Get())
            self->RestoreComposition(context.Get(), &cookie);
        }
        return result;
      });
  HRESULT edit_result = E_FAIL;
  HRESULT requested = E_OUTOFMEMORY;
  if (edit) {
    requested = pic->RequestEditSession(client_id_, edit, TF_ES_ASYNC | TF_ES_READWRITE, &edit_result);
    edit->Release();
  }
  if (FAILED(requested) || FAILED(edit_result)) {
    if (pending_segment_token_ == token) AbortSegmentCommit();
    if (pic == active_ctx_) RestoreComposition(pic);
  }
}

// Reverts the composition to the text/selection that existed before it
// started (cancel path, including Esc, focus loss and mode switch).
HRESULT CTextService::RestoreComposition(ITfContext* pic, const TfEditCookie* cookie) {
  if (!composition_ || !pic) return S_OK;
  ITfComposition* comp = composition_;
  ITfContext* ctx = active_ctx_;
  const uint64_t gen = generation_;
  CompositionOrigin origin = origin_;
  origin_ = CompositionOrigin{};
  bool ended = false;
  auto restore = [&](TfEditCookie ec) -> HRESULT {
        if (gen != generation_) return E_ABORT;
        ITfRange* range = nullptr;
        if (FAILED(comp->GetRange(&range))) return E_FAIL;
        const HRESULT hr_set =
            range->SetText(ec, 0, origin.text.c_str(),
                           static_cast<LONG>(origin.text.size()));
        if (SUCCEEDED(hr_set)) {
          comp->EndComposition(ec);
          ended = true;
          if (origin.range) {
            ITfRange* restored = nullptr;
            if (SUCCEEDED(origin.range->Clone(&restored)) && restored) {
              if (!origin.had_selection) restored->Collapse(ec, TF_ANCHOR_START);
              TF_SELECTION selection{};
              selection.range = restored;
              selection.style.ase = TF_AE_END;
              selection.style.fInterimChar = FALSE;
              if (FAILED(pic->SetSelection(ec, 1, &selection)))
                restored->Release();
            }
          }
        }
        range->Release();
        return hr_set;
      };
  const HRESULT hr = cookie ? restore(*cookie) : RunSyncEdit(pic, client_id_, restore);
  if (ended) {
    composition_ = nullptr;
    active_ctx_ = nullptr;
    composition_text_.clear();
    if (ctx) ctx->Release();
    comp->Release();
    if (origin.range) origin.range->Release();
    diag::Event("composition", "restored");
  } else {
    origin_ = origin;  // keep the snapshot for the next attempt
    diag::Failure("restore", hr);
  }
  return hr;
}

void CTextService::ApplyCompositionState(
    ITfContext* pic, bool has_commit, const std::string& commit_utf8,
    const RimeEngine::Snapshot& snap, uint64_t segment_token,
    const std::wstring& suffix) {
  if (segment_token) {
    ApplySegmentCommit(pic, autoime::Utf8ToUtf16(commit_utf8) + suffix, segment_token);
    return;
  }
  if (!pic) return;
  const autoime::EditAction action = autoime::PlanCompositionApply(
      has_commit, commit_utf8.empty(), snap.preedit_utf8.empty());
  if (action == autoime::EditAction::kRestore) {
    // Engine consumed the key but produced neither preedit nor commit
    // (composition cancelled, e.g. Esc): restore the original selection.
    if (composition_) RestoreComposition(pic);
    candidate_wnd_.Hide();
    return;
  }
  if (action == autoime::EditAction::kCommit ||
      action == autoime::EditAction::kCommitThenCompose) {
    // Write the committed prefix exactly once; a leftover pre-edit opens a
    // fresh composition after it (partial commit).
    const HRESULT hr_commit =
        FinalizeComposition(pic, autoime::Utf8ToUtf16(commit_utf8) +
                              (action == autoime::EditAction::kCommit ? suffix : L""));
    // PLAN-078 T-02/T-03 confirmation contract: the owner learned when the
    // candidate was confirmed. Report a successful host edit, or compensate a
    // failed one so the failed confirmation is not counted.
    if (SUCCEEDED(hr_commit)) {
      if (rime_session_) engine_.ConfirmCommit(rime_session_);
    } else {
      if (rime_session_) engine_.ForgetCommit(rime_session_, commit_utf8);
      return;
    }
    if (action == autoime::EditAction::kCommit) return;
  }
  const std::wstring preedit = autoime::Utf8ToUtf16(snap.preedit_utf8);
  if (!preedit.empty()) {
    if (!EnsureComposition(pic)) {
      candidate_wnd_.Hide();
      return;
    }
    UpdateCompositionText(pic, snap);
    RefreshCandidateWindow(pic);
  }
}

STDMETHODIMP CTextService::OnSetFocus(BOOL fForeground) {
  ImeLog("OnSetFocus foreground=%d", fForeground);
  if (!fForeground) {
    CloseEmoji();
    emoji_confirm_key_ = false;
    lookup_confirm_keys_.reset();
    UpdateTextEditSink(nullptr);
    HideModeHint();
    DismissChoices();
    programmer_flag_ = false;
    candidate_wnd_.Hide();
    // Revert an unfinished composition before the old context turns stale.
    if (composition_) CancelComposition();
    if (rime_session_) engine_.ClearComposition(rime_session_);
    engine_composing_ = false;
    ++generation_;
    router_.OnFocus(generation_, false);
  } else {
    router_.OnFocus(generation_, true);
    RefreshLangBar();
  }
  return S_OK;
}

STDMETHODIMP CTextService::OnTestKeyDown(ITfContext* pic, WPARAM wParam,
                                         LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  if (lookup_key_claim_.Matches(key.vk, lParam)) {
    *pfEaten = TRUE;  // A repeated test of the same event still belongs to lookup.
    return S_OK;
  }
  lookup_key_claim_ = {};
  if (LookupKey(pic, key, false)) {
    lookup_key_claim_ = {key.vk, lParam, choice_version_};
    *pfEaten = TRUE;
    return S_OK;
  }
  if (EmojiKey(pic, key, false)) { *pfEaten = TRUE; return S_OK; }
  ObserveChoiceKey(pic, key);
  current_ctx_ = pic;
  const RouteDecision decision = router_.OnTestKeyDown(key, generation_);
  if (!decision.eat && EnglishSelectionKey(pic, key, false)) {
    *pfEaten = TRUE;
    return S_OK;
  }
  if (!decision.eat) ObserveEnglishKey(pic, key);
  *pfEaten = decision.eat ? TRUE : FALSE;
  return S_OK;
}

STDMETHODIMP CTextService::OnKeyDown(ITfContext* pic, WPARAM wParam,
                                     LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  const auto lookup_claim = lookup_key_claim_;
  lookup_key_claim_ = {};
  if (lookup_claim.Matches(key.vk, lParam)) {
    if (lookup_claim.version != choice_version_ || !LookupKey(pic, key, true)) {
      ImeLog("symbol lookup dropped stale claimed key");
    }
    *pfEaten = TRUE;
    return S_OK;
  }
  if (LookupKey(pic, key, true)) { *pfEaten = TRUE; return S_OK; }
  if (EmojiKey(pic, key, true)) { *pfEaten = TRUE; return S_OK; }
  ObserveChoiceKey(pic, key);
  current_ctx_ = pic;
  const RouteDecision decision = router_.OnKeyDown(key, generation_);
  if (!decision.eat && EnglishSelectionKey(pic, key, true)) {
    *pfEaten = TRUE;
    return S_OK;
  }
  if (!decision.eat) ObserveEnglishKey(pic, key);
  *pfEaten = decision.eat ? TRUE : FALSE;
  return S_OK;
}

STDMETHODIMP CTextService::OnTestKeyUp(ITfContext* pic, WPARAM wParam,
                                       LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  current_ctx_ = pic;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  if (lookup_key_claim_.vk == key.vk) lookup_key_claim_ = {};
  if (key.vk < lookup_confirm_keys_.size() && lookup_confirm_keys_.test(key.vk)) {
    *pfEaten = TRUE;
    return S_OK;
  }
  if (key.vk == VK_RETURN && emoji_confirm_key_) {
    emoji_confirm_key_ = false;
    *pfEaten = TRUE;
    return S_OK;
  }
  router_.OnTestKeyUp(key, generation_);
  return S_OK;
}

STDMETHODIMP CTextService::OnKeyUp(ITfContext* pic, WPARAM wParam,
                                   LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  current_ctx_ = pic;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  if (lookup_key_claim_.vk == key.vk) lookup_key_claim_ = {};
  if (key.vk < lookup_confirm_keys_.size() && lookup_confirm_keys_.test(key.vk)) {
    lookup_confirm_keys_.reset(key.vk);
    *pfEaten = TRUE;
    return S_OK;
  }
  if (key.vk == VK_RETURN && emoji_confirm_key_) {
    emoji_confirm_key_ = false;
    *pfEaten = TRUE;
    return S_OK;
  }
  router_.OnKeyUp(key, generation_);
  return S_OK;
}

STDMETHODIMP CTextService::OnPreservedKey(ITfContext* context, REFGUID command,
                                          BOOL* pfEaten) {
  const int index = static_cast<int>(settings_.Get().emoji_shortcut) - 1;
  if (index >= 0 && IsEqualGUID(command, kEmojiKeyIds[index])) {
    router_.ObserveExternalChord();
    *pfEaten = !(GetKeyState(VK_MENU) & 0x8000) &&
               !(GetKeyState(VK_LWIN) & 0x8000) &&
               !(GetKeyState(VK_RWIN) & 0x8000) &&
               (candidate_wnd_.emoji().visible() || OpenEmoji(context));
    return S_OK;
  }
  *pfEaten = IsEqualGUID(command, kEnglishSelectionGuid) &&
             !(GetKeyState(VK_MENU) & 0x8000) &&
             !(GetKeyState(VK_LWIN) & 0x8000) &&
             !(GetKeyState(VK_RWIN) & 0x8000) &&
             BeginEnglishSelection(context, true);
  return S_OK;
}

void CTextService::RestoreTerminatedOrigin(TfEditCookie ec) {
  if (!origin_.range) {
    ReleaseOrigin();
    return;
  }
  ITfContext* ctx = active_ctx_ ? active_ctx_ : current_ctx_;
  if (!ctx) {
    ReleaseOrigin();
    return;
  }
  if (origin_.text.empty() && !origin_.had_selection) {
    // A collapsed insertion: the host may have left the last pre-edit spelling
    // in the document. Remove it only when the document still contains exactly
    // that spelling at the origin, then park the caret there.
    ITfRange* span = nullptr;
    if (SUCCEEDED(origin_.range->Clone(&span)) && span) {
      LONG shifted = 0;
      if (!composition_text_.empty() &&
          SUCCEEDED(span->ShiftEnd(
              ec, static_cast<LONG>(composition_text_.size()), &shifted, nullptr))) {
        std::wstring existing;
        if (ReadRangeText(ec, span, &existing) &&
            existing == composition_text_) {
          span->SetText(ec, 0, L"", 0);
          diag::Event("composition", "removed_late_preedit");
        }
      }
      span->Release();
    }
    ITfRange* caret = nullptr;
    if (SUCCEEDED(origin_.range->Clone(&caret)) && caret) {
      caret->Collapse(ec, TF_ANCHOR_START);
      TF_SELECTION selection{};
      selection.range = caret;
      selection.style.ase = TF_AE_END;
      selection.style.fInterimChar = FALSE;
      if (FAILED(ctx->SetSelection(ec, 1, &selection))) caret->Release();
    }
    ReleaseOrigin();
    return;
  }
  const HRESULT hr =
      origin_.range->SetText(ec, 0, origin_.text.c_str(),
                             static_cast<LONG>(origin_.text.size()));
  if (SUCCEEDED(hr)) {
    ITfRange* restored = nullptr;
    if (SUCCEEDED(origin_.range->Clone(&restored)) && restored) {
      if (!origin_.had_selection) restored->Collapse(ec, TF_ANCHOR_START);
      TF_SELECTION selection{};
      selection.range = restored;
      selection.style.ase = TF_AE_END;
      selection.style.fInterimChar = FALSE;
      if (FAILED(ctx->SetSelection(ec, 1, &selection))) restored->Release();
    }
    diag::Event("composition", "restored_after_termination");
  } else {
    diag::Failure("restore_terminated", hr);
  }
  ReleaseOrigin();
}

STDMETHODIMP CTextService::OnCompositionTerminated(
    TfEditCookie ecWrite, ITfComposition* pComposition) {
  ImeLog("OnCompositionTerminated");
  CloseEmoji();
  AbortSegmentCommit();
  // The host ended the composition. Write the saved original text/selection
  // back through the termination cookie first: Chromium/Edge deletes the
  // selection when the composition starts, so a cancel there would otherwise
  // lose the original text. Then release state and retire the generation so
  // late callbacks cannot write into the old target.
  RestoreTerminatedOrigin(ecWrite);
  if (composition_) {
    composition_->Release();
    composition_ = nullptr;
  }
  (void)pComposition;  // TSF has already terminated it.
  if (active_ctx_) {
    active_ctx_->Release();
    active_ctx_ = nullptr;
  }
  composition_text_.clear();
  ReleaseOrigin();
  candidate_wnd_.Hide();
  engine_composing_ = false;
  if (rime_session_) engine_.ClearComposition(rime_session_);
  ++generation_;
  router_.OnFocus(generation_, false);
  diag::Event("composition", "terminated_by_host");
  return S_OK;
}
