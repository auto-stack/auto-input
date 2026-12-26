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
#include <UIAutomationClient.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwchar>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <new>
#include <random>
#include <utility>

#include "diag.h"
#include "edit_model.h"
#include "english_candidates.h"
#include "voice_diff.h"

#ifdef Bool
#undef Bool
#endif
#include "../engine/lookup_bridge.h"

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
    {0xb3d19acd, 0xfe63, 0x43c2, {0x89, 0x8a, 0xec, 0xb0, 0xe3, 0x64, 0x56, 0x15}},
};
constexpr TF_PRESERVEDKEY kEmojiKeys[] = {
    {VK_F2, TF_MOD_CONTROL | TF_MOD_SHIFT},
    {VK_F1, TF_MOD_CONTROL | TF_MOD_SHIFT},
    {VK_F3, TF_MOD_CONTROL | TF_MOD_SHIFT},
};
constexpr GUID kSymbolKeyId = {
    0x7c8e5120, 0x3f44, 0x4b12, {0x9a, 0x41, 0x2c, 0x19, 0x80, 0x6f, 0x55, 0x31}};
constexpr TF_PRESERVEDKEY kSymbolKey = {VK_F5, TF_MOD_CONTROL | TF_MOD_SHIFT};
constexpr GUID kAiKeyId = {
    0x8f41b9c2, 0x5e17, 0x4c3a, {0x9d, 0x02, 0x6b, 0x44, 0x7e, 0x18, 0x2a, 0x90}};
constexpr TF_PRESERVEDKEY kAiKey = {VK_F4, TF_MOD_CONTROL | TF_MOD_SHIFT};
constexpr GUID kLookupKeyId = {
    0xb7c3e91a, 0x6f2d, 0x4a85, {0x9e, 0x41, 0x3d, 0x8c, 0x5a, 0x70, 0xf2, 0xb6}};
constexpr TF_PRESERVEDKEY kLookupKey = {0x4C, TF_MOD_CONTROL | TF_MOD_SHIFT};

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

// PLAN-029 bounded host reads. These never ask for the whole document: TSF
// returns at most kProgrammingVocabularyMaxBytes + 2 units on either side of
// an empty caret, and Classic Edit selects that same bounded neighbourhood for
// EM_GETSELTEXT then restores the empty selection immediately.
constexpr LONG kVocabularyReadLimit =
    static_cast<LONG>(autoime::kProgrammingVocabularyMaxBytes + 2);

bool ReadTsfVocabularyWindow(ITfContext* context, TfEditCookie cookie,
                             LONG limit, autoime::VocabularyWordWindow* out,
                             ITfRange** caret_out) {
  if (caret_out) *caret_out = nullptr;
  if (!context || !out) return false;
  TF_SELECTION selection{};
  ULONG fetched = 0;
  const HRESULT selected = context->GetSelection(
      cookie, TF_DEFAULT_SELECTION, 1, &selection, &fetched);
  if (FAILED(selected)) {
    diag::Count("vocab_read", "tsf_step", 10);
    return false;
  }
  if (fetched != 1 || !selection.range) {
    diag::Count("vocab_read", "tsf_step", 11);
    return false;
  }
  ComPtr<ITfRange> caret;
  caret.Attach(selection.range);
  BOOL empty = FALSE;
  const HRESULT emptiness = caret->IsEmpty(cookie, &empty);
  if (FAILED(emptiness)) {
    diag::Count("vocab_read", "tsf_step", 20);
    return false;
  }
  if (!empty) {
    diag::Count("vocab_read", "tsf_step", 21);
    return false;
  }

  ComPtr<ITfRange> left;
  if (FAILED(caret->Clone(left.GetAddressOf()))) {
    diag::Count("vocab_read", "tsf_step", 3);
    return false;
  }
  LONG moved = 0;
  if (FAILED(left->ShiftStart(cookie, -limit, &moved, nullptr)) ||
      moved > 0 || moved < -limit) {
    diag::Count("vocab_read", "tsf_step", 4);
    return false;
  }
  wchar_t buffer[static_cast<size_t>(kVocabularyReadLimit) + 2]{};
  ULONG read = 0;
  if (moved < 0 &&
      (FAILED(left->GetText(cookie, 0, buffer, -moved, &read)) ||
       read != static_cast<ULONG>(-moved))) {
    diag::Count("vocab_read", "tsf_step", 5);
    return false;
  }
  *out = autoime::VocabularyWordWindow{};
  out->left.assign(buffer, static_cast<size_t>(-moved));
  out->at_document_start = moved > -limit;
  ComPtr<ITfRange> right;
  if (FAILED(caret->Clone(right.GetAddressOf()))) {
    diag::Count("vocab_read", "tsf_step", 6);
    return false;
  }
  LONG right_moved = 0;
  if (FAILED(right->ShiftEnd(cookie, 1, &right_moved, nullptr)) ||
      right_moved < 0 || right_moved > 1) {
    diag::Count("vocab_read", "tsf_step", 7);
    return false;
  }
  if (right_moved == 0) {
    out->right = L'\0';
    out->right_known = true;
  } else {
    wchar_t next = 0;
    ULONG next_read = 0;
    if (FAILED(right->GetText(cookie, 0, &next, 1, &next_read)) ||
        next_read != 1) {
      diag::Count("vocab_read", "tsf_step", 8);
      return false;
    }
    out->right = next;
    out->right_known = true;
  }
  if (caret_out) {
    // The selection object returned by GetSelection is the host's live caret
    // range and moves with later typing. Store an independent clone so the
    // next batch can compare the expected old-caret + delta endpoint.
    Microsoft::WRL::ComPtr<ITfRange> anchor;
    if (FAILED(caret->Clone(anchor.GetAddressOf())) || !anchor) return false;
    *caret_out = anchor.Detach();
  }
  return true;
}

bool ReadClassicVocabularyWindow(HWND edit, LONG limit,
                                 autoime::VocabularyWordWindow* out) {
  if (!edit || !out || !IsWindow(edit)) return false;
  DWORD start = 0, end = 0;
  SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
               reinterpret_cast<LPARAM>(&end));
  if (start != end) return false;
  *out = autoime::VocabularyWordWindow{};
  // Classic Edit (including WinForms TextBox) exposes no Win32 message for a
  // bounded substring. Read just the text range around the UIA caret instead:
  // ExpandToEnclosingUnit / MoveEndpointByUnit returns at most `limit` units
  // before the caret and at most one after it, without whole-line access or a
  // temporary selection/clipboard operation.
  Microsoft::WRL::ComPtr<IUIAutomation> automation;
  HRESULT hr = CoCreateInstance(CLSID_CUIAutomation, nullptr,
                                CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(automation.GetAddressOf()));
  if (FAILED(hr) || !automation) return false;
  Microsoft::WRL::ComPtr<IUIAutomationElement> element;
  hr = automation->ElementFromHandle(edit, element.GetAddressOf());
  if (FAILED(hr) || !element) return false;
  Microsoft::WRL::ComPtr<IUIAutomationTextPattern> pattern;
  hr = element->GetCurrentPatternAs(UIA_TextPatternId,
                                    IID_PPV_ARGS(pattern.GetAddressOf()));
  if (FAILED(hr) || !pattern) return false;
  Microsoft::WRL::ComPtr<IUIAutomationTextRangeArray> selections;
  hr = pattern->GetSelection(selections.GetAddressOf());
  int count = 0;
  if (FAILED(hr) || !selections || FAILED(selections->get_Length(&count)) ||
      count != 1)
    return false;
  Microsoft::WRL::ComPtr<IUIAutomationTextRange> caret;
  hr = selections->GetElement(0, caret.GetAddressOf());
  if (FAILED(hr) || !caret) return false;
  int comparison = 1;
  if (FAILED(caret->CompareEndpoints(TextPatternRangeEndpoint_Start, caret.Get(),
                                     TextPatternRangeEndpoint_End, &comparison)) ||
      comparison != 0)
    return false;

  Microsoft::WRL::ComPtr<IUIAutomationTextRange> left;
  if (FAILED(caret->Clone(left.GetAddressOf())) || !left) return false;
  int moved = 0;
  hr = left->MoveEndpointByUnit(TextPatternRangeEndpoint_Start,
                                TextUnit_Character, -limit, &moved);
  if (FAILED(hr) || moved > 0 || moved < -limit) return false;
  BSTR left_text = nullptr;
  hr = left->GetText(limit + 2, &left_text);
  if (FAILED(hr)) return false;
  if (left_text) {
    out->left.assign(left_text, SysStringLen(left_text));
    SysFreeString(left_text);
  }
  if (out->left.size() > static_cast<size_t>(kVocabularyReadLimit)) return false;
  out->at_document_start = moved > -limit;

  Microsoft::WRL::ComPtr<IUIAutomationTextRange> right;
  if (FAILED(caret->Clone(right.GetAddressOf())) || !right) return false;
  int right_moved = 0;
  hr = right->MoveEndpointByUnit(TextPatternRangeEndpoint_End,
                                 TextUnit_Character, 1, &right_moved);
  if (FAILED(hr) || right_moved < 0 || right_moved > 1) return false;
  if (right_moved == 0) {
    out->right = L'\0';
    out->right_known = true;
  } else {
    BSTR right_text = nullptr;
    hr = right->GetText(2, &right_text);
    if (FAILED(hr) || !right_text || SysStringLen(right_text) == 0) {
      if (right_text) SysFreeString(right_text);
      return false;
    }
    out->right = right_text[0];
    SysFreeString(right_text);
    out->right_known = true;
  }
  out->caret_known = true;
  out->caret = start;
  return true;
}

std::string VocabularyPrefixFromWindow(
    const autoime::VocabularyWordWindow& window) {
  if (!window.right_known ||
      !autoime::VocabularyWindowBoundary(window.right))
    return {};
  size_t start = window.left.size();
  while (start > 0) {
    const wchar_t c = window.left[start - 1];
    const bool word = (c >= L'a' && c <= L'z') ||
                      (c >= L'A' && c <= L'Z') ||
                      (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
    if (!word) break;
    --start;
  }
  const size_t length = window.left.size() - start;
  if (length == 0 || length > autoime::kProgrammingVocabularyMaxBytes)
    return {};
  if (start == 0) {
    if (!window.at_document_start) return {};
  } else if (!autoime::VocabularyWindowBoundary(window.left[start - 1])) {
    return {};
  }
  std::string prefix;
  prefix.reserve(length);
  for (size_t i = start; i < window.left.size(); ++i) {
    const wchar_t c = window.left[i];
    if (c < 1 || c > 0x7f) return {};
    prefix.push_back(static_cast<char>(c));
  }
  if (autoime::IsProgrammingVocabularyPrefix(prefix)) return prefix;
  // Short legacy codes use the same bounded read when learning is enabled.
  return autoime::EnglishPrefix(window.left, window.at_document_start, window.right);
}

std::string TsfVocabularyPrefix(ITfContext* context, TfEditCookie cookie,
                                ComPtr<ITfRange>* caret) {
  autoime::VocabularyWordWindow window;
  if (!ReadTsfVocabularyWindow(context, cookie, kVocabularyReadLimit - 1,
                               &window, caret ? caret->ReleaseAndGetAddressOf()
                                              : nullptr))
    return {};
  return VocabularyPrefixFromWindow(window);
}

std::string ClassicVocabularyPrefix(HWND edit, DWORD* offset) {
  autoime::VocabularyWordWindow window;
  if (!ReadClassicVocabularyWindow(edit, kVocabularyReadLimit - 1, &window))
    return {};
  *offset = window.caret;
  return VocabularyPrefixFromWindow(window);
}

constexpr const wchar_t* kDashChoices[] = {L"--", L"——"};

bool IsFlagCharacter(int keysym) {
  return (keysym >= 'a' && keysym <= 'z') ||
         (keysym >= 'A' && keysym <= 'Z') ||
         (keysym >= '0' && keysym <= '9') || keysym == '_' || keysym == '-';
}

std::string WideToUtf8Text(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

bool ReadClassicTextSlice(HWND edit, DWORD start, DWORD end, std::wstring* out) {
  out->clear();
  if (!edit) return false;
  const LRESULT total = SendMessageW(edit, WM_GETTEXTLENGTH, 0, 0);
  if (total < 0 || total > (4 * 1024 * 1024) || end < start ||
      static_cast<size_t>(end) > static_cast<size_t>(total))
    return false;
  std::wstring all(static_cast<size_t>(total) + 1, L'\0');
  const LRESULT got = SendMessageW(edit, WM_GETTEXT, static_cast<WPARAM>(all.size()),
                                   reinterpret_cast<LPARAM>(all.data()));
  if (got < 0) return false;
  all.resize(static_cast<size_t>(got));
  if (end > all.size()) return false;
  *out = all.substr(start, end - start);
  return true;
}

bool CopyWideToClipboard(const std::wstring& text) {
  if (text.empty() || !OpenClipboard(nullptr)) return false;
  EmptyClipboard();
  const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
  bool ok = false;
  if (mem) {
    void* p = GlobalLock(mem);
    if (p) {
      std::memcpy(p, text.c_str(), bytes);
      GlobalUnlock(mem);
    }
    if (p && SetClipboardData(CF_UNICODETEXT, mem)) ok = true;
    else GlobalFree(mem);
  }
  CloseClipboard();
  return ok;
}

bool ReadClipboardWide(std::wstring* out) {
  if (!out || !OpenClipboard(nullptr)) return false;
  bool ok = false;
  HANDLE data = GetClipboardData(CF_UNICODETEXT);
  if (data) {
    const SIZE_T bytes = GlobalSize(data);
    const size_t max_chars = bytes / sizeof(wchar_t);
    const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(data));
    if (p && max_chars > 0) {
      const size_t n = wcsnlen_s(p, max_chars);
      if (n < max_chars && n <= 65536) {
        *out = std::wstring(p, n);
        ok = true;
      }
    }
    if (p) GlobalUnlock(data);
  }
  CloseClipboard();
  return ok;
}

}  // namespace

CTextService::~CTextService() {
  CancelVocabularyLearning();
  DropVocabularyConfirmation();
}

bool TestVocabularyIdsUnique() {
  CTextService first;
  CTextService second;
  const uint64_t a = first.NextVocabularyId();
  const uint64_t b = second.NextVocabularyId();
  const uint64_t a2 = first.NextVocabularyId();
  const uint64_t b2 = second.NextVocabularyId();
  return a != 0 && b != 0 && a != b && a != a2 && b != b2 && a2 != b2;
}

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
    constexpr wchar_t emoji_description[] = L"Open the AutoInput input panel";
    for (size_t i = 0; i < ARRAYSIZE(kEmojiKeys); ++i) {
      emoji_keys_preserved_[i] = SUCCEEDED(keystroke_mgr->PreserveKey(
          client_id_, kEmojiKeyIds[i], &kEmojiKeys[i],
          emoji_description, ARRAYSIZE(emoji_description) - 1));
    }
    constexpr wchar_t symbol_description[] = L"Open the AutoInput symbol panel";
    symbol_key_preserved_ = SUCCEEDED(keystroke_mgr->PreserveKey(
        client_id_, kSymbolKeyId, &kSymbolKey,
        symbol_description, ARRAYSIZE(symbol_description) - 1));
    constexpr wchar_t ai_description[] = L"Open the AutoInput AI assistant";
    ai_key_preserved_ = SUCCEEDED(keystroke_mgr->PreserveKey(
        client_id_, kAiKeyId, &kAiKey,
        ai_description, ARRAYSIZE(ai_description) - 1));
    constexpr wchar_t lookup_description[] = L"Open quick lookup for selected text";
    lookup_key_preserved_ = SUCCEEDED(keystroke_mgr->PreserveKey(
        client_id_, kLookupKeyId, &kLookupKey,
        lookup_description, ARRAYSIZE(lookup_description) - 1));
    ImeLog("lookup_preserve ok=%d", lookup_key_preserved_ ? 1 : 0);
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
    if (symbol_key_preserved_)
      keystroke_mgr->UnpreserveKey(kSymbolKeyId, &kSymbolKey);
    if (ai_key_preserved_)
      keystroke_mgr->UnpreserveKey(kAiKeyId, &kAiKey);
    if (lookup_key_preserved_)
      keystroke_mgr->UnpreserveKey(kLookupKeyId, &kLookupKey);
    keystroke_mgr->UnadviseKeyEventSink(client_id_);
    keystroke_mgr->Release();
  }
  key_sink_advised_ = false;
  english_key_preserved_ = false;
  for (auto& preserved : emoji_keys_preserved_) preserved = false;
  symbol_key_preserved_ = false;
  ai_key_preserved_ = false;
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
    if (!active_ctx_ || !composition_ || !rime_session_ ||
        candidate_generation_ != generation_ || IsSensitiveContext(active_ctx_) ||
        !AcceptCandidateClick(version, candidate_version_, index, candidate_count_)) {
      return;
    }
    if (ForgetNeuralSlot(index, version)) RefreshCandidateWindow(active_ctx_);
  });
  candidate_wnd_.SetVoiceCheck([this] {
    if (!VoiceTargetValid()) ClosePanel();
  });
  candidate_wnd_.SetVoiceHandler([this](uint64_t version) {
    if (!candidate_wnd_.PanelVisible() &&
        (candidate_generation_ != generation_ || version != candidate_version_)) return;
    ComPtr<ITfContext> focus;
    focus.Attach(FocusedContext());
    VoiceAction(focus.Get());
  });
  candidate_wnd_.SetEmojiHandler([this](uint64_t version) {
    if (!candidate_wnd_.PanelVisible() &&
        (candidate_generation_ != generation_ || version != candidate_version_)) return;
    ComPtr<ITfContext> focus;
    focus.Attach(FocusedContext());
    OpenEmoji(focus.Get());
  });
  candidate_wnd_.SetSymbolHandler([this](uint64_t version) {
    if (!candidate_wnd_.PanelVisible() &&
        (candidate_generation_ != generation_ || version != candidate_version_)) return;
    ComPtr<ITfContext> focus;
    focus.Attach(FocusedContext());
    OpenSymbol(focus.Get());
  });
  candidate_wnd_.emoji().SetSubmit([this](std::wstring text) { SubmitEmoji(std::move(text)); });
  candidate_wnd_.emoji().SetCancel([this] { ClosePanel(true); });
  candidate_wnd_.emoji().SetFavorite([this](const std::string& id, bool add, std::string* save) {
    return EnsureEngine() && engine_.SetEmojiFavorite(id, add, save);
  });
  candidate_wnd_.symbol().SetSubmit([this](std::wstring text) { SubmitEmoji(std::move(text)); });
  candidate_wnd_.SetAiHandler([this](uint64_t version) {
    if (!candidate_wnd_.PanelVisible() &&
        (candidate_generation_ != generation_ || version != candidate_version_)) return;
    ComPtr<ITfContext> focus;
    focus.Attach(FocusedContext());
    OpenAi(focus.Get());
  });
  candidate_wnd_.SetAiCheck([this] { PollAi(); });
  candidate_wnd_.symbol().SetCancel([this] { ClosePanel(true); });
  candidate_wnd_.symbol().SetLookup([this](const std::string& code, std::vector<std::wstring>* items) {
    items->clear();
    if (!EnsureEngine()) return false;
    constexpr uint32_t kMaxPages = 20;
    for (uint32_t page = 0; page < kMaxPages; ++page) {
      std::vector<std::wstring> chunk;
      bool more = false;
      if (!engine_.LookupOffline(autoime::LookupKind::kSymbol, code, page, &chunk, &more))
        return false;
      items->insert(items->end(), chunk.begin(), chunk.end());
      if (!more || chunk.empty()) break;
    }
    return true;
  });
  // Caret-follow timer: re-query the host caret while the popup is visible so
  // window moves/zoom are picked up without another keypress.
  candidate_wnd_.SetRefreshHandler([this] {
    PollNeural();
    if (vocabulary_refresh_pending_ || vocabulary_confirmation_pending_ ||
        !vocabulary_observe_pending_.empty() || english_query_pending_ ||
        !english_prefix_.empty()) {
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
  ClosePanel();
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
  candidate_wnd_.SetSymbolHandler(nullptr);
  candidate_wnd_.SetAiHandler(nullptr);
  candidate_wnd_.SetAiCheck(nullptr);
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
  if (ClassicPassword(ClassicEditWindowForTarget())) return true;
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
                  scopes[i] == IS_NUMERIC_PASSWORD ||
                  scopes[i] == IS_NUMERIC_PIN || scopes[i] == IS_ALPHANUMERIC_PIN ||
                  scopes[i] == IS_ALPHANUMERIC_PIN_SET)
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
  ClearNeuralContextAndView();
  ClosePanel();
  UpdateTextEditSink(nullptr);
  HideModeHint();
  DismissChoices("tsf-doc-focus");
  programmer_flag_ = false;
  RefreshLangBar();
  return S_OK;
}

STDMETHODIMP CTextService::OnPushContext(ITfContext*) {
  ClosePanel();
  DismissChoices("tsf-context-push");
  UpdateTextEditSink(nullptr);
  RefreshLangBar();
  return S_OK;
}

STDMETHODIMP CTextService::OnPopContext(ITfContext*) {
  ClosePanel();
  DismissChoices("tsf-context-pop");
  UpdateTextEditSink(nullptr);
  RefreshLangBar();
  return S_OK;
}

void CTextService::UpdateTextEditSink(ITfContext* context) {
  if (context == text_edit_context_) return;
  // PLAN-029: a context handoff or a deliberate sink removal (focus loss,
  // mode switch, panel action, deactivate) invalidates any in-flight token and
  // queued selection confirmation. Ordinary typing reattaches the same context
  // without entering this branch.
  CancelVocabularyLearning();
  DropVocabularyConfirmation();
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
  if (context == emoji_context_ && record && !ai_applying_) {
    BOOL moved = FALSE;
    record->GetSelectionStatus(&moved);
    ComPtr<IEnumTfRanges> changes;
    ComPtr<ITfRange> changed;
    ULONG count = 0;
    if (moved || (SUCCEEDED(record->GetTextAndPropertyUpdates(
          TF_GTP_INCL_TEXT, nullptr, 0, changes.GetAddressOf())) &&
          changes && changes->Next(1, changed.GetAddressOf(), &count) == S_OK && count)) {
      if (candidate_wnd_.ai().visible()) diag::Event("ai", "close_edit_sink");
      ClosePanel(true);
    }
  }
  if (context != text_edit_context_ || english_applying_ || !record) return S_OK;
  const bool learn_vocabulary = ascii_mode_ &&
      settings_.Get().programming_vocabulary_learning;
  if (learn_vocabulary) ScheduleVocabularyRefresh(context);
  if (!ascii_mode_ || !settings_.Get().english_candidates) {
    DismissEnglishPage();
    if (learn_vocabulary) ScheduleVocabularyRefresh(context);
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
    if (learn_vocabulary) {
      // Revalidate after releasing the edit lock, using only the bounded read.
      return S_OK;
    }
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
    if (CanLearnVocabulary(context)) UpdateTextEditSink(context);
    else UpdateTextEditSink(nullptr);
    DismissEnglishPage();
    return;
  }
  UpdateTextEditSink(context);
  DismissEnglishPage();
  if (!key.mods.ctrl && !key.mods.alt && !key.mods.win &&
      ((key.vk >= 'A' && key.vk <= 'Z') || key.vk == VK_BACK ||
       (settings_.Get().programming_vocabulary_learning &&
        (key.vk == VK_OEM_MINUS || (key.vk >= '0' && key.vk <= '9') ||
         (key.vk >= VK_NUMPAD0 && key.vk <= VK_NUMPAD9))))) {
    // Classic Edit may not report host-owned text changes through TSF.
    // The posted refresh runs after the editor has applied the original key.
    ScheduleEnglishQuery(context);
  }
}

bool CTextService::CanLearnVocabulary(ITfContext* context) {
  if (!settings_.Get().programming_vocabulary_learning) return false;
  auto reject = [](const char* reason) {
    diag::Event("vocabulary", reason);
    return false;
  };
  if (!context || !ascii_mode_ || english_applying_ || composition_)
    return reject("gate_mode");
  if (!engine_.ready() || !rime_session_)
    return reject("gate_engine");
  if (!autoime::ProgrammingVocabularyPathEnabled(
          settings_.Get().programming_vocabulary_learning, engine_.ready(),
          engine_.disabled(), engine_.ProgrammingVocabularySupported()))
    return reject(engine_.disabled() ? "gate_engine" : "gate_unsupported");
  return CanReadVocabularyField(context);
}

bool CTextService::CanReadVocabularyField(ITfContext* context) {
  if (!context || !CanUseFocusedEditor(context) || !LearningKeyboardEnabled() ||
      !SymbolKeyboardEnabled(context)) return false;
  return VocabularyFieldSafe(context);
}

bool CTextService::VocabularyFieldSafe(ITfContext* context) {
  TF_STATUS status{};
  return context && SUCCEEDED(context->GetStatus(&status)) &&
         !((status.dwStaticFlags | status.dwDynamicFlags) & TF_SD_READONLY) &&
         LearningScopeSafe(context);
}

bool CTextService::LearningKeyboardEnabled() {
  if (!thread_mgr_) return false;
  ITfCompartmentMgr* manager = nullptr;
  if (FAILED(thread_mgr_->QueryInterface(
          IID_ITfCompartmentMgr, reinterpret_cast<void**>(&manager))) ||
      !manager)
    return false;
  ITfCompartment* compartment = nullptr;
  const HRESULT got = manager->GetCompartment(
      GUID_COMPARTMENT_KEYBOARD_DISABLED, &compartment);
  manager->Release();
  if (FAILED(got) || !compartment) {
    if (compartment) compartment->Release();
    return false;
  }
  VARIANT value{};
  VariantInit(&value);
  const HRESULT read = compartment->GetValue(&value);
  compartment->Release();
  if (FAILED(read)) return false;
  bool safe = false;
  if (value.vt == VT_EMPTY) safe = true;
  else if (value.vt == VT_I4) safe = value.lVal == 0;
  else if (value.vt == VT_BOOL) safe = value.boolVal == VARIANT_FALSE;
  VariantClear(&value);
  return safe;
}

bool CTextService::LearningScopeSafe(ITfContext* context) {
  bool safe = true;
  const HRESULT hr = RunSyncEdit(
      context, client_id_, TF_ES_READ,
      [&](TfEditCookie cookie) -> HRESULT {
        // An explicit input scope can be exposed as an app/read-only property
        // or as the document property. Query both. Only documented "no value"
        // shapes are treated as ordinary; access/selection failures reject.
        Microsoft::WRL::ComPtr<ITfReadOnlyProperty> app_property;
        const HRESULT app_hr =
            context->GetAppProperty(kPropInputScope,
                                    app_property.GetAddressOf());
        if ((app_hr != S_OK && app_hr != S_FALSE) ||
            (app_hr == S_OK && !app_property)) {
          diag::Count("vocab_scope", "app_property_hr",
                      static_cast<long>(app_hr));
          safe = false;
          return S_OK;
        }
        TF_SELECTION selection{};
        ULONG fetched = 0;
        if (FAILED(context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1,
                                         &selection, &fetched)) ||
            fetched != 1 || !selection.range) {
          safe = false;
          return S_OK;
        }
        BOOL empty = FALSE;
        if (!composition_ &&
            (FAILED(selection.range->IsEmpty(cookie, &empty)) || !empty)) {
          selection.range->Release();
          safe = false;
          return S_OK;
        }
        auto inspect = [&](ITfRange* range, auto* property,
                           const char* source) -> bool {
          if (!property) return true;
          VARIANT value{};
          VariantInit(&value);
          const HRESULT read = property->GetValue(cookie, range, &value);
          bool allowed = false;
          if (SUCCEEDED(read) &&
              (value.vt == VT_EMPTY || value.vt == VT_NULL)) {
            allowed = true;
          } else if (SUCCEEDED(read)) {
            IUnknown* unknown =
                value.vt == VT_UNKNOWN
                    ? value.punkVal
                    : (value.vt == VT_DISPATCH ? value.pdispVal : nullptr);
            if (unknown) {
              ComPtr<ITfInputScope> scope;
              if (SUCCEEDED(unknown->QueryInterface(
                      IID_ITfInputScope,
                      reinterpret_cast<void**>(scope.GetAddressOf()))) &&
                  scope) {
                InputScope* scopes = nullptr;
                UINT count = 0;
                if (SUCCEEDED(scope->GetInputScopes(&scopes, &count)) &&
                    (count == 0 || scopes)) {
                  allowed = true;
                  for (UINT i = 0; i < count; ++i) {
                    if (scopes[i] == IS_PASSWORD ||
                        scopes[i] == IS_NUMERIC_PASSWORD ||
                        scopes[i] == IS_NUMERIC_PIN ||
                        scopes[i] == IS_ALPHANUMERIC_PIN ||
                        scopes[i] == IS_ALPHANUMERIC_PIN_SET) {
                      allowed = false;
                      break;
                    }
                  }
                }
                if (scopes) CoTaskMemFree(scopes);
              }
            }
          }
          if (!allowed) {
            diag::Count("vocab_scope", source, static_cast<long>(read));
            diag::Count("vocab_scope", "value_type",
                        static_cast<long>(value.vt));
          }
          VariantClear(&value);
          return allowed;
        };

        if (app_hr == S_OK && app_property) {
          if (!inspect(selection.range, app_property.Get(), "app_value"))
            safe = false;
        }
        if (safe) {
          ITfProperty* document_property = nullptr;
          const HRESULT doc_hr =
              context->GetProperty(kPropInputScope, &document_property);
          if (doc_hr == S_OK && document_property) {
            if (!inspect(selection.range, document_property,
                         "document_value"))
              safe = false;
          } else if (doc_hr != S_FALSE && doc_hr != E_FAIL) {
            // E_FAIL with no property is the documented ordinary shape used by
            // hosts (for example WinForms) that expose no document scope.
            diag::Count("vocab_scope", "document_property_hr",
                        static_cast<long>(doc_hr));
            safe = false;
          }
          if (document_property) document_property->Release();
        }
        selection.range->Release();
        return S_OK;
      });
  return hr == S_OK && safe;
}

bool CTextService::ReadVocabularyWindow(ITfContext* context,
                                        VocabularyWordWindow* out,
                                        ITfRange** new_anchor,
                                        ITfRange* previous_anchor, int delta,
                                        bool* anchor_matches) {
  if (new_anchor) *new_anchor = nullptr;
  if (anchor_matches) *anchor_matches = false;
  if (!context || !out) return false;
  if (HWND edit = FocusedClassicEdit()) {
    if (anchor_matches) *anchor_matches = true;
    const bool ok = ReadClassicVocabularyWindow(edit, kVocabularyReadLimit, out);
    if (!ok) diag::Event("vocabulary", "read_classic_failed");
    return ok;
  }
  bool read = false;
  bool matched = true;
  const HRESULT hr = RunSyncEdit(
      context, client_id_, TF_ES_READ, [&](TfEditCookie ec) -> HRESULT {
        VocabularyWordWindow local;
        ITfRange* caret = nullptr;
        if (!ReadTsfVocabularyWindow(context, ec, kVocabularyReadLimit, &local,
                                     &caret))
          return S_FALSE;
        if (previous_anchor && anchor_matches) {
          matched = false;
          // The stored anchor is an independent range. Measure the current
          // caret back by the host-applied net delta and require it to land on
          // the stored anchor's start. Using the fresh caret as the moving
          // side avoids relying on whether an edited range auto-expanded.
          ComPtr<ITfRange> before;
          if (SUCCEEDED(caret->Clone(before.GetAddressOf())) && before) {
            LONG moved = 0;
            const HRESULT shifted =
                delta == 0
                    ? S_OK
                    : before->ShiftStart(ec, -delta, &moved, nullptr);
            if (SUCCEEDED(shifted) && (delta == 0 || moved == -delta)) {
              LONG comparison = 0;
              if (SUCCEEDED(before->CompareStart(ec, previous_anchor,
                                                 TF_ANCHOR_START,
                                                 &comparison)) &&
                  comparison == 0)
                matched = true;
            }
          }
          *anchor_matches = matched;
        }
        *out = std::move(local);
        if (new_anchor) *new_anchor = caret;
        else if (caret) caret->Release();
        read = true;
        return S_OK;
      });
  if (!SUCCEEDED(hr) || !read) diag::Count("vocab_read", "tsf_hr", static_cast<long>(hr));
  return SUCCEEDED(hr) && read;
}

void CTextService::CancelVocabularyLearning() {
  vocabulary_state_.Reset();
  if (vocabulary_stream_anchor_) {
    vocabulary_stream_anchor_->Release();
    vocabulary_stream_anchor_ = nullptr;
  }
  vocabulary_stream_caret_known_ = false;
  vocabulary_stream_caret_ = 0;
  vocabulary_refresh_pending_ = false;
  vocabulary_test_pending_ = false;
  vocabulary_queued_keys_.clear();
  vocabulary_batch_retry_ = 0;
}

void CTextService::DropVocabularyConfirmation() {
  vocabulary_confirmation_pending_ = false;
  if (vocabulary_confirmation_anchor_) {
    vocabulary_confirmation_anchor_->Release();
    vocabulary_confirmation_anchor_ = nullptr;
  }
  vocabulary_confirmation_caret_known_ = false;
  vocabulary_confirmation_caret_ = 0;
  vocabulary_confirmation_word_.clear();
  vocabulary_confirmation_prefix_.clear();
  vocabulary_confirmation_revision_ = 0;
  vocabulary_confirmation_generation_ = 0;
}

uint64_t CTextService::NextVocabularyId() {
  if (vocabulary_id_next_ == 0) {
    std::random_device rd;
    uint64_t seed = (static_cast<uint64_t>(rd()) << 32) ^ rd();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    seed ^= static_cast<uint64_t>(counter.QuadPart);
    seed ^= static_cast<uint64_t>(reinterpret_cast<uintptr_t>(this));
    vocabulary_id_next_ = seed ? seed : 1;
  }
  const uint64_t id = vocabulary_id_next_++;
  return id ? id : ++vocabulary_id_next_;
}

void CTextService::ScheduleVocabularyRefresh(ITfContext* context) {
  if (!context || context != text_edit_context_ ||
      !candidate_wnd_.EnsureCreated(GetFocus())) {
    CancelVocabularyLearning();
    return;
  }
  vocabulary_refresh_pending_ = true;
  candidate_wnd_.RefreshAfterInput();
}

void CTextService::FlushVocabularyConfirmation() {
  if (!vocabulary_confirmation_pending_) return;
  const std::string word = vocabulary_confirmation_word_;
  const std::string prefix = vocabulary_confirmation_prefix_;
  const uint64_t revision = vocabulary_confirmation_revision_;
  const uint64_t confirmed_generation = vocabulary_confirmation_generation_;
  ITfRange* anchor = vocabulary_confirmation_anchor_;
  const bool caret_known = vocabulary_confirmation_caret_known_;
  const DWORD expected_caret = vocabulary_confirmation_caret_;
  bool eligible = text_edit_context_ && ascii_mode_ &&
                  confirmed_generation == generation_ &&
                  CanLearnVocabulary(text_edit_context_);
  if (eligible) {
    VocabularyWordWindow after;
    ITfRange* fresh_anchor = nullptr;
    bool anchor_matches = true;
    const bool read = ReadVocabularyWindow(
        text_edit_context_, &after, &fresh_anchor,
        anchor ? anchor : nullptr, 0, anchor ? &anchor_matches : nullptr);
    if (fresh_anchor) fresh_anchor->Release();
    eligible =
        read && autoime::VocabularyAnchorMatches(anchor != nullptr, anchor_matches,
                                                 caret_known, expected_caret, 0, after) &&
        VocabularyWindowHasToken(after, word, false);
  }
  DropVocabularyConfirmation();
  if (!eligible || word.empty() || revision == 0) return;
  autoime::VocabularyConfirmation confirmation;
  const uint64_t id = NextVocabularyId();
  // Called from the candidate window's post-input timer, never from a key
  // callback. The engine itself revalidates revision, word/query and id.
  engine_.VocabularyConfirm(word, prefix, revision, id, &confirmation);
  diag::Event("vocabulary",
              confirmation.counted ? "confirmed_once" : "confirm_not_counted");
}

void CTextService::QueueVocabularyConfirmation(const std::string& word,
                                               const std::string& prefix,
                                               uint64_t revision,
                                               ITfRange* anchor,
                                               bool caret_known,
                                               DWORD expected_caret) {
  DropVocabularyConfirmation();
  if (word.empty() || prefix.empty() || revision == 0) {
    if (anchor) anchor->Release();
    return;
  }
  vocabulary_confirmation_pending_ = true;
  vocabulary_confirmation_anchor_ = anchor;  // ownership transferred
  vocabulary_confirmation_caret_known_ = caret_known;
  vocabulary_confirmation_caret_ = expected_caret;
  vocabulary_confirmation_word_ = word;
  vocabulary_confirmation_prefix_ = prefix;
  vocabulary_confirmation_revision_ = revision;
  vocabulary_confirmation_generation_ = generation_;
  if (candidate_wnd_.EnsureCreated(GetFocus())) {
    vocabulary_refresh_pending_ = true;
    candidate_wnd_.RefreshAfterInput();
  } else {
    DropVocabularyConfirmation();
  }
}

void CTextService::FlushVocabularyObservations() {
  if (vocabulary_observe_pending_.empty()) return;
  std::vector<std::string> pending;
  pending.swap(vocabulary_observe_pending_);
  if (!autoime::ProgrammingVocabularyPathEnabled(
          settings_.Get().programming_vocabulary_learning, engine_.ready(),
          engine_.disabled(), engine_.ProgrammingVocabularySupported()))
    return;
  for (const std::string& word : pending) {
    autoime::VocabularyObservation observation;
    const bool sent =
        engine_.VocabularyObserve(word, NextVocabularyId(), &observation);
    diag::Event("vocabulary",
                sent && observation.ok
                    ? (observation.persisted ? "observe_persisted"
                                             : "observe_pending")
                    : "observe_not_counted");
  }
}

void CTextService::RefreshVocabulary() {
  vocabulary_test_pending_ = false;
  if (vocabulary_confirmation_pending_) FlushVocabularyConfirmation();
  if (!vocabulary_queued_keys_.empty()) {
    std::vector<char> queued;
    queued.swap(vocabulary_queued_keys_);
    vocabulary_refresh_pending_ = false;
    ComPtr<ITfContext> context = text_edit_context_;
    if (!context || !CanLearnVocabulary(context.Get())) {
      CancelVocabularyLearning();
    } else {
      bool invalid_key = false;
      int delta = 0;
      for (const char code : queued) {
        if (code == 0) invalid_key = true;
        if (code == '\b') --delta;
        else if (code != 0) ++delta;
      }
      if (invalid_key) {
        CancelVocabularyLearning();
        diag::Event("vocabulary", "invalid_key_batch_discard");
        return;
      }
      ITfRange* prior_anchor = vocabulary_stream_anchor_;
      vocabulary_stream_anchor_ = nullptr;
      const bool prior_caret_known = vocabulary_stream_caret_known_;
      const DWORD prior_caret = vocabulary_stream_caret_;
      VocabularyWordWindow after;
      ITfRange* fresh_anchor = nullptr;
      bool anchor_matches = true;
      const bool read = ReadVocabularyWindow(
          context.Get(), &after, &fresh_anchor, prior_anchor, delta,
          prior_anchor ? &anchor_matches : nullptr);
      const bool anchor_ok = autoime::VocabularyAnchorMatches(
          prior_anchor != nullptr, anchor_matches, prior_caret_known,
          prior_caret, delta, after);
      after.anchor_valid = anchor_ok;
      if (!read && vocabulary_batch_retry_ < 32) {
        // Some TSF hosts briefly present a non-empty selection while finishing
        // a key edit. Do not discard the whole batch or emit anything: keep the
        // previous anchor and the ordered key codes, then retry on a later
        // timer tick. Bounded so an unreadable field still ends unobserved.
        if (prior_anchor) {
          vocabulary_stream_anchor_ = prior_anchor;
          prior_anchor = nullptr;
        }
        if (fresh_anchor) {
          fresh_anchor->Release();
          fresh_anchor = nullptr;
        }
        ++vocabulary_batch_retry_;
        std::vector<char> later;
        later.swap(vocabulary_queued_keys_);
        vocabulary_queued_keys_ = queued;
        vocabulary_queued_keys_.insert(vocabulary_queued_keys_.end(),
                                       later.begin(), later.end());
        if (context && context.Get() == text_edit_context_ &&
            candidate_wnd_.EnsureCreated(GetFocus())) {
          vocabulary_refresh_pending_ = true;
          // The English candidate panel may be visible while a word is still
          // being verified. A retry must run even then; otherwise no further
          // key would restart the timer and the batch would hang unresolved.
          candidate_wnd_.RefreshAfterInputEvenIfVisible();
        } else {
          CancelVocabularyLearning();
        }
        return;
      }
      vocabulary_batch_retry_ = 0;
      if (prior_anchor) prior_anchor->Release();
      std::vector<std::string> completed;
      if (read && anchor_ok &&
          vocabulary_state_.ApplyObservedBatch(after, queued, &completed)) {
        vocabulary_stream_anchor_ = fresh_anchor;
        fresh_anchor = nullptr;
        if (after.caret_known) {
          vocabulary_stream_caret_known_ = true;
          vocabulary_stream_caret_ = after.caret;
        } else {
          vocabulary_stream_caret_known_ = false;
          vocabulary_stream_caret_ = 0;
        }
        for (const std::string& word : completed)
          vocabulary_observe_pending_.push_back(word);
      } else {
        if (!read) diag::Event("vocabulary", "batch_read_failed");
        else if (!anchor_ok)
          diag::Event("vocabulary", "batch_anchor_discard");
        else diag::Event("vocabulary", "batch_mismatch_discard");
        vocabulary_state_.Reset();
        vocabulary_stream_caret_known_ = false;
        vocabulary_stream_caret_ = 0;
      }
      if (fresh_anchor) fresh_anchor->Release();
      FlushVocabularyObservations();
      return;
    }
  }
  if (vocabulary_refresh_pending_) {
    vocabulary_refresh_pending_ = false;
    ComPtr<ITfContext> context = text_edit_context_;
    if (!context || !CanLearnVocabulary(context.Get())) {
      CancelVocabularyLearning();
    } else if (vocabulary_state_.active()) {
      ITfRange* prior_anchor = vocabulary_stream_anchor_;
      vocabulary_stream_anchor_ = nullptr;
      const bool prior_caret_known = vocabulary_stream_caret_known_;
      const DWORD prior_caret = vocabulary_stream_caret_;
      VocabularyWordWindow after;
      ITfRange* fresh_anchor = nullptr;
      bool anchor_matches = true;
      const bool read = ReadVocabularyWindow(
          context.Get(), &after, &fresh_anchor, prior_anchor, 0,
          prior_anchor ? &anchor_matches : nullptr);
      const bool anchor_ok = autoime::VocabularyAnchorMatches(
          prior_anchor != nullptr, anchor_matches, prior_caret_known,
          prior_caret, 0, after);
      after.anchor_valid = anchor_ok;
      if (read && anchor_ok && vocabulary_state_.StillCurrent(after)) {
        if (prior_anchor) prior_anchor->Release();
        prior_anchor = nullptr;
        vocabulary_stream_anchor_ = fresh_anchor;
        fresh_anchor = nullptr;
        if (after.caret_known) {
          vocabulary_stream_caret_known_ = true;
          vocabulary_stream_caret_ = after.caret;
        }
      } else if (!read) {
        // A transient selection during Notepad's completion of a key must not
        // tear down a queued batch that is still retrying. Keep the prior
        // anchor; the next key or queued verification will require a readable
        // window before any observation can be emitted.
        if (prior_anchor) {
          vocabulary_stream_anchor_ = prior_anchor;
          prior_anchor = nullptr;
        }
        if (fresh_anchor) {
          fresh_anchor->Release();
          fresh_anchor = nullptr;
        }
      } else {
        if (prior_anchor) prior_anchor->Release();
        prior_anchor = nullptr;
        if (fresh_anchor) {
          fresh_anchor->Release();
          fresh_anchor = nullptr;
        }
        CancelVocabularyLearning();
        diag::Event("vocabulary", "stale_active_discard");
      }
      if (prior_anchor) prior_anchor->Release();
      if (fresh_anchor) fresh_anchor->Release();
    }
  }
  // Writes to the owner happen only here in the candidate-window post-input
  // timer, never in OnKeyDown. Confirmation is sent before new observations
  // so a just-completed selection cannot be invalidated by another word.
  FlushVocabularyObservations();
}

void CTextService::ObserveVocabularyKey(ITfContext* context,
                                        const KeyEvent& key,
                                        bool from_test) {
  if (!CanLearnVocabulary(context)) {
    if (!from_test) CancelVocabularyLearning();
    return;
  }
  if (key.mods.ctrl || key.mods.alt || key.mods.win) {
    if (!from_test) CancelVocabularyLearning();
    return;
  }
  if (key.vk == VK_SHIFT || key.vk == VK_CONTROL || key.vk == VK_MENU) return;
  if (!from_test) UpdateTextEditSink(context);
  const bool backspace = key.vk == VK_BACK;
  const bool space = key.vk == VK_SPACE;
  char character = 0;
  if (!backspace && !space) {
    if (key.vk >= 'A' && key.vk <= 'Z') {
      const bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
      const bool upper = key.mods.shift != caps;
      character = static_cast<char>(key.vk);
      if (!upper) character = static_cast<char>(character - 'A' + 'a');
    } else if (key.vk >= VK_NUMPAD0 && key.vk <= VK_NUMPAD9) {
      if ((GetKeyState(VK_NUMLOCK) & 1) != 0)
        character = static_cast<char>('0' + (key.vk - VK_NUMPAD0));
    } else {
      const int keysym = KeysymForVk(key.vk, key.mods.shift);
      if (keysym > 0 && keysym <= 0x7f) {
        const char c = static_cast<char>(keysym);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_')
          character = c;
      }
    }
  }
  char code = 0;
  if (backspace) code = '\b';
  else if (space) code = ' ';
  else code = character ? character : 0;
  // Capture the very first physical key's pre-edit position too. This is
  // tentative metadata only. Never infer an edit from a matching suffix.
  if (!vocabulary_state_.active() && vocabulary_queued_keys_.empty() && code) {
    if (vocabulary_stream_anchor_) vocabulary_stream_anchor_->Release();
    vocabulary_stream_anchor_ = nullptr;
    vocabulary_stream_caret_known_ = false;
    if (HWND edit = FocusedClassicEdit()) {
      DWORD start = 0, end = 0;
      SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                   reinterpret_cast<LPARAM>(&end));
      if (start != end) return;
      vocabulary_stream_caret_ = start;
      vocabulary_stream_caret_known_ = true;
    } else {
      ComPtr<ITfRange> anchor;
      const HRESULT hr = RunSyncEdit(context, client_id_, TF_ES_READ,
          [&](TfEditCookie ec) -> HRESULT {
            TF_SELECTION selection{};
            ULONG fetched = 0;
            if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1,
                                              &selection, &fetched)) ||
                fetched != 1 || !selection.range) return S_FALSE;
            ComPtr<ITfRange> caret;
            caret.Attach(selection.range);
            BOOL empty = FALSE;
            if (FAILED(caret->IsEmpty(ec, &empty)) || !empty) return S_FALSE;
            return caret->Clone(anchor.GetAddressOf());
          });
      if (hr != S_OK || !anchor || context != text_edit_context_) return;
      vocabulary_stream_anchor_ = anchor.Detach();
    }
  }
  if (vocabulary_queued_keys_.size() >= 2 * kVocabularyReadLimit) {
    vocabulary_queued_keys_.back() = 0;  // invalidate the entire overlong batch
    return;
  }
  vocabulary_queued_keys_.push_back(code);
  if (from_test) {
    vocabulary_test_pending_ = true;
    vocabulary_test_key_ = key;
    vocabulary_test_generation_ = generation_;
    // A Test-only host inserts pass-through keys itself. Queueing here does not
    // advance the verified state; the post-input timer must prove the host
    // applied these codes at the anchored caret before anything is emitted.
    if (context && context == text_edit_context_ &&
        candidate_wnd_.EnsureCreated(GetFocus())) {
      vocabulary_refresh_pending_ = true;
      candidate_wnd_.RefreshAfterInput();
    } else {
      vocabulary_queued_keys_.pop_back();
      vocabulary_test_pending_ = false;
    }
  } else {
    ScheduleVocabularyRefresh(context);
  }
}

bool CTextService::BeginEnglishSelection(ITfContext* context, bool apply) {
  if (english_prefix_.empty() || context != text_edit_context_ ||
      !CanOfferEnglish(context)) return false;
  if (settings_.Get().programming_vocabulary_learning &&
      !CanReadVocabularyField(context))
    return false;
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
  if (settings_.Get().programming_vocabulary_learning &&
      !CanReadVocabularyField(context)) {
    DismissEnglishPage();
    return false;
  }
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
  RefreshVocabulary();
  ComPtr<ITfContext> context = text_edit_context_;
  if (!CanOfferEnglish(context.Get())) {
    DismissEnglishPage();
    return;
  }
  // Do not send a query that may include vocabulary matches unless the strict
  // field proof succeeds. This runs in the post-input timer (outside the key
  // callback), so a transient host selection cannot make the proof ambiguous.
  if (settings_.Get().programming_vocabulary_learning &&
      !CanReadVocabularyField(context.Get())) {
    DismissEnglishPage();
    return;
  }
  const bool querying = english_query_pending_;
  const bool learn_vocabulary = autoime::ProgrammingVocabularyPathEnabled(
      settings_.Get().programming_vocabulary_learning, engine_.ready(),
      engine_.disabled(), engine_.ProgrammingVocabularySupported());
  HWND edit = FocusedClassicEdit();
  DWORD offset = 0;
  LONG moved = 0;
  ComPtr<ITfRange> caret;
  std::string prefix;
  if (edit) {
    if (learn_vocabulary) prefix = ClassicVocabularyPrefix(edit, &offset);
    else prefix = ClassicEnglishPrefix(edit, &offset);
  } else {
    RunSyncEdit(context.Get(), client_id_, TF_ES_READ, [&](TfEditCookie ec) {
      if (learn_vocabulary)
        prefix = TsfVocabularyPrefix(context.Get(), ec, &caret);
      else prefix = TsfEnglishPrefix(context.Get(), ec, &caret);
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

bool CTextService::SendEnglishQuery(ITfContext* context, bool extended,
                                     bool keyboard_enabled,
                                     const std::function<bool()>& send) {
  if (extended && (!keyboard_enabled || !VocabularyFieldSafe(context)))
    return false;
  if (extended) {
    if (HWND edit = FocusedClassicEdit()) {
      DWORD start = 0, end = 0;
      SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                   reinterpret_cast<LPARAM>(&end));
      if (start != end) return false;
    }
  }
  return send();
}

bool CTextService::LoadEnglishPage(const std::string& prefix, int page) {
  const bool extended = settings_.Get().programming_vocabulary_learning;
  ComPtr<ITfContext> context = text_edit_context_;
  if (!engine_.ready() || engine_.disabled() ||
      (extended && (!CanUseFocusedEditor(context.Get()) ||
                    !SymbolKeyboardEnabled(context.Get())))) return false;
  std::vector<std::wstring> candidates;
  std::vector<uint8_t> sources;
  uint64_t revision = 0;
  bool more = false;
  if (!SendEnglishQuery(context.Get(), extended, !extended || LearningKeyboardEnabled(),
        [&] { return engine_.EnglishCandidates(prefix, page, &candidates, &more,
                                                &revision, extended && autoime::IsProgrammingVocabularyPrefix(prefix)
                                                    ? &sources : nullptr); }) ||
      candidates.empty())
    return false;
  if (page == 0) english_vocabulary_revision_ = revision;
  else if (revision != english_vocabulary_revision_) return false;
  if (sources.size() != candidates.size())
    sources.assign(candidates.size(), 0);
  english_candidate_sources_ = std::move(sources);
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
      !CanOfferEnglish(context.Get()) ||
      (settings_.Get().programming_vocabulary_learning &&
       !CanReadVocabularyField(context.Get()))) {
    DismissEnglishPage();
    return;
  }
  const bool automatic =
      index < static_cast<int>(english_candidate_sources_.size()) &&
      english_candidate_sources_[static_cast<size_t>(index)] == 1 &&
      english_vocabulary_revision_ != 0;
  // An already painted slot can outlive learning permission or a forget.
  // Re-read its identity before editing either host, never after the fact.
  if (automatic) {
    std::vector<std::wstring> current;
    std::vector<uint8_t> sources;
    bool more = false;
    uint64_t revision = 0;
    if (!CanLearnVocabulary(context.Get()) ||
        !engine_.EnglishCandidates(english_prefix_, english_page_.page_no,
                                    &current, &more, &revision, &sources) ||
        revision != english_vocabulary_revision_ ||
        static_cast<size_t>(index) >= current.size() ||
        sources.size() != current.size() || sources[index] != 1 ||
        current[index] != english_page_.candidates[index] ||
        context.Get() != text_edit_context_ || version != english_page_.version) {
      DismissEnglishPage();
      return;
    }
  }
  const std::wstring replacement = english_page_.candidates[index];
  const std::string prefix = english_prefix_;
  const uint64_t vocabulary_revision = english_vocabulary_revision_;
  const auto length = static_cast<LONG>(prefix.size());
  bool wrote_automatic = false;
  ITfRange* confirmation_anchor = nullptr;
  bool confirmation_caret_known = false;
  DWORD confirmation_caret = 0;
  english_applying_ = true;
  if (english_edit_) {
    HWND edit = FocusedClassicEdit();
    DWORD offset = 0;
    std::string current;
    if (edit == english_edit_ && settings_.Get().programming_vocabulary_learning &&
        engine_.ProgrammingVocabularySupported())
      current = ClassicVocabularyPrefix(edit, &offset);
    else if (edit == english_edit_ && !automatic)
      current = ClassicEnglishPrefix(edit, &offset);
    if (edit == english_edit_ && current == prefix &&
        offset == english_offset_) {
      SendMessageW(edit, EM_SETSEL, offset - length, offset);
      if (GetFocus() == edit) {
        SendMessageW(edit, EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(replacement.c_str()));
        if (automatic) {
          VocabularyWordWindow after;
          DWORD start = 0, end = 0;
          SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                       reinterpret_cast<LPARAM>(&end));
          const std::string original = WideToUtf8Text(replacement);
          wrote_automatic =
              start == end &&
              ReadClassicVocabularyWindow(edit, kVocabularyReadLimit, &after) &&
              after.caret_known &&
              after.caret == offset - static_cast<DWORD>(length) + replacement.size() &&
              VocabularyWindowHasToken(after, original, false);
          if (wrote_automatic) {
            confirmation_caret_known = true;
            confirmation_caret = after.caret;
          }
        }
      }
    }
  } else if (english_caret_) {
    ComPtr<ITfRange> original = english_caret_;
    const HRESULT selection = RunSyncEdit(context.Get(), client_id_, [&](TfEditCookie ec) {
      ComPtr<ITfRange> caret;
      std::string current;
      if (settings_.Get().programming_vocabulary_learning &&
          engine_.ProgrammingVocabularySupported())
        current = TsfVocabularyPrefix(context.Get(), ec, &caret);
      else if (!automatic) current = TsfEnglishPrefix(context.Get(), ec, &caret);
      if (current != prefix) return S_FALSE;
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
      if (SUCCEEDED(hr) && automatic) {
        VocabularyWordWindow after;
        ITfRange* current_caret = nullptr;
        const std::string spelled = WideToUtf8Text(replacement);
        const bool read = ReadTsfVocabularyWindow(
            context.Get(), ec, kVocabularyReadLimit, &after, &current_caret);
        wrote_automatic =
            read && current_caret &&
            VocabularyWindowHasToken(after, spelled, false);
        if (wrote_automatic && current_caret) {
          confirmation_anchor = current_caret;  // transfer to timer binder
        } else if (current_caret) {
          current_caret->Release();
        }
        if (!wrote_automatic) return S_FALSE;
      }
      return hr;
    });
    (void)selection;
  }
  english_applying_ = false;
  CancelVocabularyLearning();
  DismissEnglishPage();
  if (wrote_automatic) {
    QueueVocabularyConfirmation(WideToUtf8Text(replacement), prefix,
                                vocabulary_revision, confirmation_anchor,
                                confirmation_caret_known, confirmation_caret);
    confirmation_anchor = nullptr;
  }
  if (confirmation_anchor) confirmation_anchor->Release();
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
  CancelVocabularyLearning();
  if (!EnsureEngine()) return false;
  return engine_.OpenUi(1);
}

bool CTextService::OpenSettings() {
  CancelVocabularyLearning();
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
  if (neural_view_.active() && (keysym == 0x20 || keysym == 0xff20 || keysym == 0xff0d) &&
      rime_modifiers == 0) {
    key_answered_ = true;
    const size_t hi = static_cast<size_t>(neural_view_.highlight() < 0 ? 0 : neural_view_.highlight());
    if (neural_has_sug_ && hi >= neural_view_.items().size()) {
      const auto sug = neural_sug_item_;
      const bool sug_pred = neural_sug_is_prediction_;
      const uint64_t ver = candidate_version_;
      if (sug_pred) (void)AdoptNeuralPrediction(sug.id.text, ver);
      else (void)ApplySelectedNeuralIdentity(sug.id, ver);
      return true;
    }
    const autoime::NeuralViewItem* vi = neural_view_.MapSlot(hi, candidate_version_, generation_);
    if (vi && !vi->is_prediction) {
      const auto ident = vi->id;
      (void)ApplySelectedNeuralIdentity(ident, candidate_version_);
    } else {
      InvalidateNeuralView();
      RedrawNeuralCandidateWindow();
    }
    return true;
  }
  // Selection digits map through the active view inside TrySelectCandidateByKey,
  // so they must NOT clear the view before that call. Other forwarded keys invalidate first.
  const bool view_digit = neural_view_.active() && keysym >= '1' && keysym <= '9' &&
      rime_modifiers == 0 &&
      static_cast<size_t>(keysym - '1') <
          (std::min)(neural_view_.items().size(), native_display_count_);
  if (!view_digit) {
    if (keysym == 0xff1b) ClearNeuralContextAndView();
    else InvalidateNeuralView();
  }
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
  ClosePanel();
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

bool CTextService::StrokeEditorAllowed(ITfContext* context) {
  ComPtr<ITfContext> keep_alive(context);
  TF_STATUS status{};
  return !ascii_mode_ && !composition_ && !engine_composing_ && !choice_ctx_ &&
         !pending_segment_token_ && CanUseFocusedEditor(context) &&
         context->GetStatus(&status) == S_OK &&
         !((status.dwStaticFlags | status.dwDynamicFlags) & TF_SD_READONLY) &&
         LearningKeyboardEnabled() && SymbolKeyboardEnabled(context) &&
         LearningScopeSafe(context);
}

bool CTextService::OpenStrokeChoices() {
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  if (candidate_wnd_.visible() || !StrokeEditorAllowed(context.Get())) return false;
  auto& stroke = candidate_wnd_.stroke();
  stroke.SetCancel([this] { ClosePanel(); });
  stroke.SetLookup([this](const std::string& code, uint32_t page,
                          std::vector<std::wstring>* items, bool* more) {
    if (!VoiceTargetValid() || !StrokeEditorAllowed(emoji_context_)) {
      ClosePanel();
      return false;
    }
    const auto version = candidate_wnd_.stroke().version();
    if (!EnsureEngine()) return false;
    if (!candidate_wnd_.stroke().visible() || version != candidate_wnd_.stroke().version())
      return false;
    if (!VoiceTargetValid() || !StrokeEditorAllowed(emoji_context_)) {
      ClosePanel();
      return false;
    }
    return engine_.LookupOffline(autoime::LookupKind::kStroke, code, page, items, more);
  });
  stroke.SetSubmit([this](std::wstring text) {
    const auto version = candidate_wnd_.stroke().version();
    const auto epoch = generation_;
    ComPtr<ITfContext> context(emoji_context_);
    const auto current = [&] {
      const auto& picker = candidate_wnd_.stroke();
      return picker.visible() && picker.version() == version &&
             epoch == generation_ && context.Get() == emoji_context_ &&
             emoji_generation_ == epoch && emoji_owner_ == GetFocus();
    };
    const auto eligible = [&] {
      return current() && VoiceTargetValid() && StrokeEditorAllowed(context.Get()) &&
             current();
    };
    if (eligible()) {
      if (const auto classic = emoji_classic_edit_) {
        DWORD start = 0, end = 0;
        SendMessageW(classic, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                     reinterpret_cast<LPARAM>(&end));
        if (classic == FocusedClassicEdit() && start == end && start == emoji_start_ &&
            !(GetWindowLongPtrW(classic, GWL_STYLE) & ES_READONLY) && current()) {
          ClosePanel();
          if (epoch == generation_ && classic == FocusedClassicEdit())
            SendMessageW(classic, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
        }
      } else {
        RunSyncEdit(context.Get(), client_id_, [&](TfEditCookie ec) {
          // No nested edit session. Revalidate the selection and scope while
          // holding the write cookie, after any reentrant TSF callbacks.
          BOOL empty = FALSE;
          TF_STATUS status{};
          if (!current() || composition_ || ascii_mode_ ||
              context->GetStatus(&status) != S_OK ||
              ((status.dwStaticFlags | status.dwDynamicFlags) & TF_SD_READONLY) ||
              !LearningKeyboardEnabled() || !SymbolKeyboardEnabled(context.Get()) ||
              !current() || !SameEmojiSelection(ec) || !emoji_selection_ ||
              emoji_selection_->IsEmpty(ec, &empty) != S_OK || !empty ||
              !SymbolScopeAllowed(context.Get(), ec, emoji_selection_) || !current())
            return E_ABORT;
          ClosePanel();
          if (generation_ != epoch || composition_) return E_ABORT;
          return FinalizeComposition(context.Get(), text, &ec);
        });
      }
    }
    if (current()) ClosePanel();
  });
  programmer_flag_ = false;
  return OpenPanel(context.Get(), PanelKind::Stroke);
}

bool CTextService::OpenSymbolChoices() {
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  if (!CanUseFocusedEditor(context.Get())) return false;
  programmer_flag_ = false;
  return OpenSymbol(context.Get());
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
  if (!dashes) return false;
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

void CTextService::DismissChoices(const char* /*reason*/) {
  if (!choice_ctx_) return;
  ComPtr<ITfContext> old;
  old.Attach(choice_ctx_);
  choice_ctx_ = nullptr;
  ComPtr<ITfRange> caret;
  caret.Attach(choice_caret_);
  choice_caret_ = nullptr;
  choice_edit_ = nullptr;
  dash_choices_ = false;
  ++choice_version_;
  candidate_version_ = 0;
  candidate_count_ = 0;
  ClosePanel();
  candidate_wnd_.Hide();
}

void CTextService::SelectChoice(int index, uint64_t version) {
  if (!choice_ctx_ || !version || version != candidate_version_) return;
  const bool dashes = dash_choices_;
  ComPtr<ITfContext> context;
  context.Attach(FocusedContext());
  if (version != candidate_version_) return;
  if (!dashes) {
    DismissChoices();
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
  VariantInit(&value);
  const HRESULT hr = property->GetValue(ec, caret, &value);
  // Ranges without an explicit input-scope override report E_FAIL/VT_EMPTY;
  // defer those to the full sensitive-context check (compartment, classic
  // ES_PASSWORD and selection ITfInputScope password/PIN values). Non-empty or
  // otherwise malformed results still fail closed.
  if (hr == static_cast<HRESULT>(0x80004005L) && value.vt == VT_EMPTY) {
    VariantClear(&value);
    // Callers (OpenPanel / VoiceTargetValid) already ran CanUseFocusedEditor ->
    // IsSensitiveContext before entering this edit session. Still verify the
    // selection's own ITfInputScope with the current cookie (no nested session).
    bool pw = false;
    ITfProperty* doc_prop = nullptr;
    if (!pw && SUCCEEDED(context->GetProperty(kPropInputScope, &doc_prop)) && doc_prop) {
      TF_SELECTION sel{};
      ULONG fetched = 0;
      if (SUCCEEDED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) &&
          fetched == 1 && sel.range) {
        VARIANT pv{};
        VariantInit(&pv);
        if (SUCCEEDED(doc_prop->GetValue(ec, sel.range, &pv))) {
          IUnknown* unk = pv.vt == VT_UNKNOWN ? pv.punkVal :
                          (pv.vt == VT_DISPATCH ? pv.pdispVal : nullptr);
          ITfInputScope* scope = nullptr;
          if (unk && SUCCEEDED(unk->QueryInterface(IID_ITfInputScope,
                                                   reinterpret_cast<void**>(&scope))) &&
              scope) {
            InputScope* scopes = nullptr;
            UINT count = 0;
            if (SUCCEEDED(scope->GetInputScopes(&scopes, &count)) && (!count || scopes)) {
              for (UINT i = 0; i < count; ++i) {
                if (scopes[i] == IS_PASSWORD || scopes[i] == IS_NUMERIC_PASSWORD ||
                    scopes[i] == IS_NUMERIC_PIN || scopes[i] == IS_ALPHANUMERIC_PIN ||
                    scopes[i] == IS_ALPHANUMERIC_PIN_SET) {
                  pw = true;
                  break;
                }
              }
              CoTaskMemFree(scopes);
            }
            scope->Release();
          }
        }
        VariantClear(&pv);
        sel.range->Release();
      }
      doc_prop->Release();
    }
    if (pw) ImeLog("symbol lookup scope selection password blocked");
    return !pw;
  }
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
  InvalidateNeuralView();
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
HWND CTextService::ClassicEditWindowForTarget() const {
  return FocusedClassicEditWindow();
}

bool CTextService::HasEditorForegroundFocus() {
  return GetFocus() && IsWindowEnabled(GetFocus()) &&
         GetAncestor(GetFocus(), GA_ROOT) == GetForegroundWindow();
}

bool CTextService::CanUseFocusedEditor(ITfContext* context) {
  if (!context || !HasEditorForegroundFocus() || IsSensitiveContext(context))
    return false;
  const HWND classic = ClassicEditWindowForTarget();
  if (classic && (ClassicPassword(classic) || (GetWindowLongPtrW(classic, GWL_STYLE) & ES_READONLY))) return false;
  TF_STATUS status{};
  ComPtr<ITfContext> focused;
  focused.Attach(FocusedContext());
  return focused.Get() == context && SUCCEEDED(context->GetStatus(&status)) &&
         !(status.dwDynamicFlags & TF_SD_READONLY);
}

bool CTextService::OpenEmoji(ITfContext* context) { return OpenPanel(context, PanelKind::Emoji); }
bool CTextService::OpenSymbol(ITfContext* context) { return OpenPanel(context, PanelKind::Symbol); }

bool CTextService::VoiceTargetValid() {
  ComPtr<ITfContext> target(emoji_context_);
  if (!target || emoji_owner_ != GetFocus() || emoji_generation_ != generation_ ||
      !CanUseFocusedEditor(target.Get()) || target.Get() != emoji_context_ ||
      (emoji_candidate_version_ && (!composition_ || active_ctx_ != target.Get() ||
                                   emoji_candidate_version_ != candidate_version_))) return false;
  if (emoji_classic_edit_) {
    if (emoji_classic_edit_ != FocusedClassicEdit()) return false;
    DWORD start = 0, end = 0;
    SendMessageW(emoji_classic_edit_, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                 reinterpret_cast<LPARAM>(&end));
    if (start != emoji_start_ || end != emoji_end_) return false;
  }
  return RunSyncEdit(target.Get(), client_id_, TF_ES_READ, [&](TfEditCookie ec) {
    return (emoji_classic_edit_ || SameEmojiSelection(ec)) && emoji_selection_ &&
           SymbolScopeAllowed(target.Get(), ec, emoji_selection_)
        ? S_OK : S_FALSE;
  }) == S_OK;
}

bool CTextService::VoiceAction(ITfContext* context) {
  CancelVocabularyLearning();
  diag::Event("voice", "action_invoke");
  auto& voice = candidate_wnd_.voice();
  if (candidate_wnd_.PanelVisible() && (context != emoji_context_ ||
      emoji_generation_ != generation_ || emoji_owner_ != GetFocus())) {
    ClosePanel();
    return false;
  }
  if (voice.visible()) {
    // Stopping capture needs no edit lock. Retrying starts a new worker and
    // therefore requires a fresh validation of the original target.
    if (voice.state() == autoime::VoicePanel::State::Error && !VoiceTargetValid()) {
      ClosePanel();
      return false;
    }
    if (voice.state() == autoime::VoicePanel::State::Preview) ClosePanel(true);
    else if (voice.state() == autoime::VoicePanel::State::Error)
      return OpenPanel(context, PanelKind::Voice);
    else voice.Stop();
    return true;
  }
  return OpenPanel(context, PanelKind::Voice);
}

bool CTextService::OpenPanel(ITfContext* context, PanelKind kind) {
  CancelVocabularyLearning();
  if ((kind == PanelKind::Symbol && candidate_wnd_.symbol().visible()) ||
      (kind == PanelKind::Emoji && candidate_wnd_.emoji().visible()) ||
      !CanUseFocusedEditor(context)) {
    diag::Event("panel", "open_cannot_use_focused");
    return false;
  }
  if (kind != PanelKind::Ai) CloseAiResources();
  if (candidate_wnd_.PanelVisible() && (context != emoji_context_ ||
      emoji_generation_ != generation_ || emoji_owner_ != GetFocus())) {
    ClosePanel();
    return false;
  }
  if (choice_ctx_ && !dash_choices_) DismissChoices();
  const bool switching = candidate_wnd_.PanelVisible();
  if (!switching) ClosePanel();
  const bool composing = composition_ && active_ctx_ == context;
  if (composition_ && !composing) return false;
  if (kind == PanelKind::Voice && composing) {
    RimeEngine::Snapshot page;
    if (!engine_.GetContext(rime_session_, &page) || page.version != candidate_version_ ||
        page.segment_local || page.highlighted < 0 ||
        static_cast<size_t>(page.highlighted) >= page.candidates.size()) {
      ShowModeHint(context, L"请先完成选字");
      return true;
    }
  }
  if (!switching) {
    emoji_classic_edit_ = ClassicPassword(ClassicEditWindowForTarget()) ? nullptr : ClassicEditWindowForTarget();
    if (emoji_classic_edit_) {
      SendMessageW(emoji_classic_edit_, EM_GETSEL,
                   reinterpret_cast<WPARAM>(&emoji_start_),
                   reinterpret_cast<LPARAM>(&emoji_end_));
    }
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
    if (kind == PanelKind::Stroke) {
      BOOL empty = FALSE;
      if (selection.style.fInterimChar || range->IsEmpty(ec, &empty) != S_OK || !empty ||
          (emoji_classic_edit_ && emoji_start_ != emoji_end_)) return E_ACCESSDENIED;
    }
    if ((kind == PanelKind::Voice || kind == PanelKind::Stroke) &&
        !SymbolScopeAllowed(context, ec, range.Get()))
      return E_ACCESSDENIED;
    HRESULT clone = S_OK;
    if (!switching || (kind == PanelKind::Voice && !emoji_selection_))
      clone = range->Clone(&emoji_selection_);
    BOOL clipped = FALSE;
    if (view) view->GetTextExt(ec, range.Get(), &caret, &clipped);
    return clone;
  });
  if ((read != S_OK && (!emoji_classic_edit_ || kind == PanelKind::Voice)) ||
      (kind == PanelKind::Stroke && (read != S_OK || !emoji_selection_))) {
    diag::Failure("panel_open_read", static_cast<long>(read));
    ClosePanel(true);
    return false;
  }
  if (IsRectEmpty(&caret) && caret.left == 0 && caret.top == 0) {
    POINT pt{};
    GetCaretPos(&pt);
    ClientToScreen(GetFocus(), &pt);
    caret = {pt.x, pt.y, pt.x + 1, pt.y + 20};
  }
  UpdateTextEditSink(context);
  if (!switching) {
    if (emoji_context_) emoji_context_->Release();
    emoji_context_ = context;
    emoji_context_->AddRef();
    emoji_owner_ = GetFocus();
    emoji_generation_ = generation_;
    emoji_candidate_version_ = composing ? candidate_version_ : 0;
  }
  if (kind == PanelKind::Voice) {
    const auto vs = settings_.Get();
    autoime::VoiceOptions vo;
    vo.enhanced_offline = vs.voice_enhanced_offline;
    vo.use_hotwords = vs.voice_hotwords_enabled;
    vo.enable_stream = vs.voice_stream_preview;
    vo.preheat = vs.voice_preheat;
    vo.hotwords = autoime::Utf8ToUtf16(vs.voice_hotword_terms);
    candidate_wnd_.voice().SetOptions(vo);
  }
  const bool ok = candidate_wnd_.OpenPanel(kind, emoji_owner_, caret,
      kind == PanelKind::Emoji ? settings_.Get().emoji_favorites : std::string{});
  if (!ok) {
    diag::Event("panel", "open_wnd_failed");
    ClosePanel(true);
    return false;
  }
  return true;
}

void CTextService::ClosePanel(bool restore_candidate) {
  if (restore_candidate && voice_preview_backup_valid_ &&
      candidate_wnd_.ai().visible() &&
      candidate_wnd_.ai().source() == autoime::AiSource::kVoicePreview) {
    const bool target_ok = emoji_context_ && emoji_generation_ == generation_ &&
        emoji_owner_ == GetFocus() && CanUseFocusedEditor(emoji_context_);
    if (target_ok) {
      const std::wstring back_text = voice_preview_backup_text_;
      const std::wstring back_orig = voice_preview_backup_original_;
      voice_preview_backup_valid_ = false;
      CloseAiResources();
      candidate_wnd_.ReturnToVoicePreview(back_text, back_orig);
      return;
    }
  }
  voice_preview_backup_valid_ = false;
  if (candidate_wnd_.ai().visible()) diag::Event("ai", "close_panel");
  CloseAiResources();
  ComPtr<ITfContext> saved;
  saved.Attach(emoji_context_);
  emoji_context_ = nullptr;
  const bool restore = restore_candidate && saved && emoji_owner_ == GetFocus();
  candidate_wnd_.ClosePanel(restore);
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
  if (emoji_confirm_vk_ && key.vk == emoji_confirm_vk_) {
    if (key.repeat) return true;
    if (apply) emoji_confirm_vk_ = 0;
  }
  if (AiKey(context, key, apply)) return true;
  if ((key.vk == VK_F1 || key.vk == VK_F2 || key.vk == VK_F3) && key.mods.ctrl && key.mods.shift &&
      !key.mods.alt && !key.mods.win) {
    const int index = static_cast<int>(settings_.Get().emoji_shortcut) - 1;
    if (index >= 0 && key.vk == kEmojiKeys[index].uVKey && CanUseFocusedEditor(context)) {
      router_.ObserveExternalChord();
      return !apply || key.repeat || candidate_wnd_.emoji().visible() || OpenEmoji(context);
    }
    if (key.vk == VK_F1 && CanUseFocusedEditor(context)) {
      router_.ObserveExternalChord();
      return !apply || key.repeat || candidate_wnd_.voice().visible() || VoiceAction(context);
    }
  }
  if (key.vk == VK_F5 && key.mods.ctrl && key.mods.shift &&
      !key.mods.alt && !key.mods.win && CanUseFocusedEditor(context)) {
    router_.ObserveExternalChord();
    return !apply || key.repeat || candidate_wnd_.symbol().visible() || OpenSymbol(context);
  }
  auto& emoji = candidate_wnd_.emoji();
  auto& symbol = candidate_wnd_.symbol();
  const bool expanded = candidate_wnd_.PanelVisible();
  if (expanded && (emoji_context_ != context || emoji_generation_ != generation_ ||
                   emoji_owner_ != GetFocus())) {
    if (apply) ClosePanel();
    return false;
  }
  const bool bare = !key.mods.shift && !key.mods.ctrl && !key.mods.alt && !key.mods.win;
  if (bare) {
    const bool current_page = candidate_wnd_.visible() && candidate_version_ != 0 &&
                              candidate_generation_ == generation_;
    if (key.vk == VK_F1 && (candidate_wnd_.voice().visible() ||
        ((expanded || current_page) && CanUseFocusedEditor(context)))) {
      return !apply || key.repeat || VoiceAction(context);
    }
    if (key.vk == VK_F3 && (expanded || (current_page && CanUseFocusedEditor(context)))) {
      if (!apply || key.repeat) return true;
      if (!emoji.visible()) return OpenEmoji(context);
      ClosePanel(true);
      return true;
    }
    if (key.vk == VK_F5 && (expanded || (current_page && CanUseFocusedEditor(context)))) {
      if (!apply || key.repeat) return true;
      if (!symbol.visible()) return OpenSymbol(context);
      ClosePanel(true);
      return true;
    }
    if (!expanded && key.vk == VK_F2 && current_page && candidate_wnd_.can_segment() &&
        composition_ && active_ctx_ == context && !ascii_mode_ && !IsSensitiveContext(context)) {
      if (apply && !key.repeat) ToggleSegmentAt(candidate_version_);
      return true;
    }
  }
  if (!expanded) return false;
  auto& voice = candidate_wnd_.voice();
  if (voice.visible()) {
    if (bare && (key.vk == VK_ESCAPE || key.vk == VK_RETURN ||
                 key.vk == VK_UP || key.vk == VK_DOWN ||
                 (key.vk == VK_F2 && voice.has_original()))) {
      if (!apply || key.repeat) return true;
      if (key.vk == VK_ESCAPE) ClosePanel(true);
      else if (key.vk == VK_F2) voice.RestoreOriginal();
      else if (key.vk == VK_UP || key.vk == VK_DOWN) voice.Scroll(key.vk == VK_UP ? -1 : 1);
      else if (voice.state() == autoime::VoicePanel::State::Preview) {
        if (VoiceTargetValid()) SubmitEmoji(voice.text());
        else ClosePanel();
        emoji_confirm_vk_ = VK_RETURN;
      } else voice.Stop();
      return true;
    }
    // Modifier-only presses may precede a panel chord. Pass shortcuts to the
    // host, and close the voice session before regular typing resumes.
    if (key.vk == VK_CONTROL || key.vk == VK_SHIFT || key.vk == VK_MENU) return false;
    if (apply) ClosePanel(true);
    return false;
  }
  auto& stroke = candidate_wnd_.stroke();
  if (stroke.visible()) {
    const bool handled = stroke.HandleKey(key, apply);
    if (handled && key.mods.shift) router_.ObserveExternalChord();
    if (handled && apply && key.vk == VK_RETURN && !stroke.visible())
      emoji_confirm_vk_ = VK_RETURN;
    if (!handled && apply && key.vk != VK_SHIFT && key.vk != VK_CONTROL && key.vk != VK_MENU)
      ClosePanel();
    return handled;
  }
  const bool handled = symbol.visible() ? symbol.HandleKey(key, apply)
                                        : emoji.HandleKey(key, apply);
  if (handled && key.mods.shift) router_.ObserveExternalChord();
  const bool confirm_key = key.vk == VK_RETURN ||
      (symbol.visible() && (key.vk == VK_SPACE ||
       (!key.mods.shift && ((key.vk >= '1' && key.vk <= '6') ||
        (key.vk >= VK_NUMPAD1 && key.vk <= VK_NUMPAD6)))));
  if (handled && apply && confirm_key && !candidate_wnd_.PanelVisible()) {
    emoji_confirm_vk_ = key.vk;
  }
  return handled;
}

void CTextService::SubmitEmoji(std::wstring text) {
  ComPtr<ITfContext> context(emoji_context_);
  if (!context || emoji_generation_ != generation_ || emoji_owner_ != GetFocus() ||
      !CanUseFocusedEditor(context.Get())) {
    ClosePanel();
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
    ClosePanel();
    return;
  }
  if (composition_) {
    RimeEngine::Snapshot page;
    const uint64_t expected = emoji_candidate_version_;
    const bool complete = expected && active_ctx_ == context.Get() &&
        engine_.GetContext(rime_session_, &page) && page.version == expected &&
        !page.segment_local && page.highlighted >= 0 &&
        static_cast<size_t>(page.highlighted) < page.candidates.size();
    ClosePanel();
    if (!complete || !ApplySelectedCandidate(page.highlighted, page.version, text)) {
      RefreshCandidateWindow(context.Get());
      ShowModeHint(context.Get(), L"请先完成选字");
    }
  } else if (classic) {
    ClosePanel();
    DismissEnglishPage();
    DismissChoices();
    SendMessageW(classic, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text.c_str()));
  } else {
    RunSyncEdit(context.Get(), client_id_, [&](TfEditCookie ec) {
      if (!SameEmojiSelection(ec)) return E_ABORT;
      ClosePanel();
      DismissEnglishPage();
      DismissChoices();
      return FinalizeComposition(context.Get(), text, &ec);
    });
    ClosePanel();
  }
}

void CTextService::BindAiCallbacks() {
  if (ai_callbacks_bound_) return;
  auto& panel = candidate_wnd_.ai();
  panel.SetActionHandler([this](autoime::AiAction action) { RunAiAction(action); });
  panel.SetAcceptHandler([this] { AcceptAiResult(false); });
  panel.SetInsertHandler([this] { AcceptAiResult(true); });
  panel.SetCopyHandler([this] { CopyAiResult(false); });
  panel.SetCancelHandler([this] { ClosePanel(true); });
  panel.SetLocationHandler([this] { ToggleAiLocation(); });
  panel.SetFocusInputHandler([this](bool focused) {
    if (focused) {
      EnsureAiImeSession();
    } else if (ai_ime_session_) {
      engine_.ClearComposition(ai_ime_session_);
      candidate_wnd_.ai().ClearImePreview();
    }
    candidate_wnd_.RefreshAiPanel();
  });
  panel.SetInputEditHandler([this] {
    CancelActiveAiJob();
    ++ai_epoch_;
    candidate_wnd_.ai().SetReadyStatus(L"输入已修改，请重新执行动作");
    candidate_wnd_.RefreshAiPanel();
  });
  ai_callbacks_bound_ = true;
}

void CTextService::CancelActiveAiJob() {
  if (ai_request_id_ && ai_jobs_) ai_jobs_->Cancel(ai_request_id_);
  ai_request_id_ = 0;
}

void CTextService::CloseAiResources() {
  CancelActiveAiJob();
  if (ai_jobs_) ai_jobs_->ForgetOther(0);
  if (ai_ime_session_) {
    engine_.DestroySession(ai_ime_session_);
    ai_ime_session_ = 0;
  }
  ai_result_input_.clear();
  ai_result_epoch_ = 0;
  ai_candidate_highlight_ = -1;
  ai_original_input_.clear();
  ++ai_epoch_;
}

bool CTextService::OpenAi(ITfContext* context) {
  CancelVocabularyLearning();
  BindAiCallbacks();
  if (candidate_wnd_.ai().visible()) return true;
  if (!CanUseFocusedEditor(context)) { diag::Event("ai", "open_not_focusable"); return false; }
  TF_STATUS status{};
  if (SUCCEEDED(context->GetStatus(&status)) && (status.dwStaticFlags & TF_SD_READONLY))
    return false;
  if (candidate_wnd_.PanelVisible() &&
      (context != emoji_context_ || emoji_generation_ != generation_ ||
       emoji_owner_ != GetFocus())) {
    diag::Event("ai", "open_wrong_panel_target");
    ClosePanel(false);
    return false;
  }

  const bool from_voice_preview =
      candidate_wnd_.voice().visible() &&
      candidate_wnd_.voice().state() == autoime::VoicePanel::State::Preview &&
      emoji_context_ == context;
  const std::wstring voice_text = from_voice_preview
                                      ? candidate_wnd_.voice().text() : std::wstring();
  const std::wstring voice_orig_for_backup = from_voice_preview &&
      !candidate_wnd_.voice().original_text().empty()
      ? candidate_wnd_.voice().original_text() : voice_text;
  autoime::AiSource source = autoime::AiSource::kQuestion;
  std::wstring input, original, source_label;
  int candidate_highlight = -1;

  if (composition_ && !from_voice_preview) {
    if (active_ctx_ != context || !rime_session_ ||
        candidate_generation_ != generation_ || !candidate_version_) {
      ShowModeHint(context, L"请先完成选字");
      return false;
    }
    RimeEngine::Snapshot snap;
    if (!engine_.GetContext(rime_session_, &snap) ||
        snap.version != candidate_version_ || snap.candidates.empty() ||
        snap.highlighted < 0 ||
        static_cast<size_t>(snap.highlighted) >= snap.candidates.size()) {
      ShowModeHint(context, L"请先完成选字");
      return false;
    }
    autoime::AiCandidateRead read;
    if (!engine_.ReadCompleteCandidate(
            rime_session_, snap.version, snap.highlighted,
            snap.candidates[snap.highlighted], &read) ||
        read.status != autoime::AiCandidateStatus::kComplete ||
        read.text != snap.candidates[snap.highlighted]) {
      if (read.status == autoime::AiCandidateStatus::kUnsupported)
        ShowModeHint(context, L"共享引擎不支持只读候选判定，请更新后重试");
      else if (read.status == autoime::AiCandidateStatus::kStale)
        ShowModeHint(context, L"候选已变化，请重试");
      else
        ShowModeHint(context, L"局部或覆盖不明的候选不发送，请先完成选字");
      return false;
    }
    source = autoime::AiSource::kCandidate;
    input = original = read.text;
    source_label = L"完整候选原文（只读取值）";
    candidate_highlight = snap.highlighted;
  } else if (from_voice_preview) {
    if (voice_text.empty()) {
      ShowModeHint(context, L"语音预览为空");
      return false;
    }
    source = autoime::AiSource::kVoicePreview;
    input = original = voice_text;
    source_label = L"语音定稿预览（仅发当前定稿）";
  } else {
    std::wstring sel_text;
    const HWND classic_win = ClassicEditWindowForTarget();
    HWND classic_src = (classic_win && !ClassicPassword(classic_win)) ? classic_win : nullptr;
    bool captured = false;
    if (classic_src) {
      DWORD cs = 0, ce = 0;
      SendMessageW(classic_src, EM_GETSEL, reinterpret_cast<WPARAM>(&cs),
                   reinterpret_cast<LPARAM>(&ce));
      if (ReadClassicTextSlice(classic_src, cs, ce, &sel_text)) captured = true;
    } else {
      const HRESULT read_hr = RunSyncEdit(context, client_id_, TF_ES_READ,
          [&](TfEditCookie ec) -> HRESULT {
        TF_SELECTION sel{};
        ULONG count = 0;
        if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &count)) ||
            count != 1 || !sel.range)
          return E_FAIL;
        ComPtr<ITfRange> range;
        range.Attach(sel.range);
        if (IsSensitiveContext(context)) return E_ACCESSDENIED;
        std::wstring t;
        if (!ReadRangeText(ec, range.Get(), &t)) return E_FAIL;
        sel_text = t;
        return S_OK;
      });
      if (read_hr == S_OK) captured = true;
      else if (read_hr == E_ACCESSDENIED) return false;
    }
    if (!captured) return false;
    source = sel_text.empty() ? autoime::AiSource::kQuestion : autoime::AiSource::kSelection;
    input = original = sel_text;
    source_label = source == autoime::AiSource::kSelection ? L"编辑器选区" : L"提问（独立输入）";
  }

  CloseAiResources();
  if (!OpenPanel(context, PanelKind::Ai)) { diag::Event("ai", "open_panel_failed"); return false; }
  diag::Event("ai", "open_ok");
  ai_original_input_ = original;
  if (source == autoime::AiSource::kVoicePreview) {
    voice_preview_backup_text_ = original;
    voice_preview_backup_original_ = voice_orig_for_backup.empty() ? original : voice_orig_for_backup;
    voice_preview_backup_valid_ = true;
  } else {
    voice_preview_backup_valid_ = false;
  }
  ai_candidate_highlight_ = candidate_highlight;
  ai_accepted_once_ = false;
  ai_result_input_.clear();
  ai_result_epoch_ = 0;
  auto& panel = candidate_wnd_.ai();
  panel.Begin(source, input, autoime::AiLocation::kLocal, source_label);
  if (source == autoime::AiSource::kQuestion) {
    EnsureAiImeSession();
    if (!ai_ime_session_)
      panel.SetStatus(L"本地拼音会话未就绪，可直接输入英文问题");
  }
  candidate_wnd_.RefreshAiPanel();
  return true;
}

void CTextService::EnsureAiImeSession() {
  if (ai_ime_session_ || !EnsureEngine()) return;
  ai_ime_session_ = engine_.CreateSession();
  if (ai_ime_session_) engine_.ClearComposition(ai_ime_session_);
}

void CTextService::RefreshAiImeSnapshot() {
  auto& panel = candidate_wnd_.ai();
  if (!ai_ime_session_) {
    panel.ClearImePreview();
    return;
  }
  RimeEngine::Snapshot s;
  if (!engine_.GetContext(ai_ime_session_, &s)) return;
  panel.SetImePreview(s.preedit_utf16, s.preedit_cursor, s.candidates, s.highlighted);
}

void CTextService::DrainAiQuestionCommit() {
  if (!ai_ime_session_) return;
  bool has_commit = false;
  const std::string commit = engine_.TakeCommit(ai_ime_session_, &has_commit);
  if (has_commit && !commit.empty())
    candidate_wnd_.ai().InsertText(autoime::Utf8ToUtf16(commit));
}

bool CTextService::RouteAiImeKey(const KeyEvent& key, bool apply) {
  auto& panel = candidate_wnd_.ai();
  if (panel.source() == autoime::AiSource::kVoicePreview) return true;
  if (!panel.focus_input() || key.mods.ctrl || key.mods.alt || key.mods.win)
    return false;
  if (key.vk == VK_SHIFT || key.vk == VK_CAPITAL) return true;
  const int keysym = KeysymForVk(key.vk, key.mods.shift);
  if (!keysym) return false;
  RimeEngine::Snapshot qs;
  const bool has_preedit = ai_ime_session_ &&
      engine_.GetContext(ai_ime_session_, &qs) &&
      (qs.is_composing || !qs.candidates.empty());
  if (key.vk == VK_SPACE && !has_preedit) {
    if (apply) {
      panel.InsertText(L" ");
      candidate_wnd_.RefreshAiPanel();
    }
    return true;
  }
  if (key.vk == VK_BACK && !has_preedit) {
    if (apply) {
      panel.Backspace();
      candidate_wnd_.RefreshAiPanel();
    }
    return true;
  }
  if (key.vk == VK_UP || key.vk == VK_DOWN) {
    if (!has_preedit) {
      if (apply) panel.HandleKey(key, apply);
      return true;
    }
  } else if (key.vk == VK_LEFT || key.vk == VK_RIGHT || key.vk == VK_PRIOR ||
             key.vk == VK_NEXT || key.vk == VK_DELETE || key.vk == VK_HOME ||
             key.vk == VK_END) {
    return false;
  }
  if (key.vk >= '0' && key.vk <= '9' && !has_preedit) {
    if (apply) {
      panel.InsertText(std::wstring(1, static_cast<wchar_t>(keysym)));
      candidate_wnd_.RefreshAiPanel();
    }
    return true;
  }
  if (!apply || key.repeat) return true;
  if (ai_ime_session_) {
    const int mods = RimeModifierMask(key.mods);
    const bool consumed = engine_.ProcessKey(ai_ime_session_, keysym, mods);
    bool has_commit = false;
    const std::string commit = engine_.TakeCommit(ai_ime_session_, &has_commit);
    if (has_commit && !commit.empty()) {
      panel.InsertText(autoime::Utf8ToUtf16(commit));
    } else if (!consumed && keysym >= 32 && keysym < 127) {
      panel.InsertText(std::wstring(1, static_cast<wchar_t>(keysym)));
    }
    RefreshAiImeSnapshot();
  } else if (keysym >= 32 && keysym < 127) {
    panel.InsertText(std::wstring(1, static_cast<wchar_t>(keysym)));
  }
  candidate_wnd_.RefreshAiPanel();
  return true;
}

bool CTextService::AiKey(ITfContext* context, const KeyEvent& key, bool apply) {
  const bool bare = !key.mods.shift && !key.mods.ctrl && !key.mods.alt && !key.mods.win;
  if (key.vk == VK_F4 && key.mods.ctrl && key.mods.shift && !key.mods.alt && !key.mods.win) {
    if (!CanUseFocusedEditor(context)) return false;
    router_.ObserveExternalChord();
    if (!apply || key.repeat) return true;
    if (candidate_wnd_.ai().visible()) ClosePanel(true);
    else OpenAi(context);
    return true;
  }
  auto& panel = candidate_wnd_.ai();
  if (key.vk == VK_F4 && bare) {
    if (panel.visible()) return true;  // no recursive assistant
    const bool voice_preview = candidate_wnd_.voice().visible() &&
        candidate_wnd_.voice().state() == autoime::VoicePanel::State::Preview;
    if (voice_preview) {
      if (apply && !key.repeat) OpenAi(context);
      return true;
    }
    const bool current_page = candidate_wnd_.visible() && candidate_version_ != 0 &&
                              candidate_generation_ == generation_;
    if (current_page && CanUseFocusedEditor(context)) {
      if (apply && !key.repeat) OpenAi(context);
      return true;
    }
    return false;  // idle bare F4 stays with the host
  }
  if (!panel.visible()) return false;
  if (context != emoji_context_ || emoji_generation_ != generation_ ||
      emoji_owner_ != GetFocus()) {
    diag::Event("ai", "close_key_target_mismatch");
    if (apply) ClosePanel(false);
    return false;
  }
  if (key.mods.ctrl) {
    if (key.vk == 'L' && !key.mods.alt && !key.mods.win && !key.mods.shift) {
      if (apply && !key.repeat) panel.ActivateHit(autoime::HitLocation);
      return true;
    }
    if (panel.HandleKey(key, apply)) return true;
    if (key.vk == 'V' && !key.mods.alt && !key.mods.win && !key.mods.shift &&
        panel.focus_input()) {
      if (apply && !key.repeat && panel.source() != autoime::AiSource::kVoicePreview) {
        std::wstring pasted;
        if (ReadClipboardWide(&pasted) && !pasted.empty()) panel.InsertText(pasted);
      }
      return true;
    }
    // Never close the panel and forward arbitrary Ctrl chords into the editor.
    return true;
  }
  if (key.mods.alt || key.mods.win) return false;
  if (key.vk == VK_CONTROL || key.vk == VK_SHIFT || key.vk == VK_MENU) return false;
  if (bare && (key.vk == VK_F1 || key.vk == VK_F3 || key.vk == VK_F5)) return false;
  if (bare && key.vk == VK_F2) {
    if (panel.source() == autoime::AiSource::kVoicePreview) {
      if (apply && !key.repeat) ClosePanel(true);
      return true;
    }
    return true;  // do not segment behind the AI panel
  }
  if (key.vk == VK_ESCAPE) {
    if (apply && !key.repeat) ClosePanel(true);
    return true;
  }
  if (key.vk == VK_TAB) {
    if (apply && !key.repeat && panel.source() != autoime::AiSource::kVoicePreview)
      panel.ActivateHit(autoime::HitInput);
    return true;
  }
  if (key.vk == VK_RETURN && bare && panel.source() == autoime::AiSource::kVoicePreview &&
      panel.state() == autoime::AiPanel::State::Error) {
    if (apply && !key.repeat) ClosePanel(true);
    return true;
  }
  if (key.vk == VK_RETURN) {
    RimeEngine::Snapshot qs;
    const bool ime_preedit = panel.focus_input() && ai_ime_session_ &&
        engine_.GetContext(ai_ime_session_, &qs) &&
        (qs.is_composing || !qs.candidates.empty());
    if (ime_preedit) {
      if (!apply || key.repeat) return true;
      engine_.ProcessKey(ai_ime_session_, 0xff0d, RimeModifierMask(key.mods));
      DrainAiQuestionCommit();
      RefreshAiImeSnapshot();
      candidate_wnd_.RefreshAiPanel();
      return true;
    }
    if (!apply || key.repeat) return true;
    if (panel.focus_input() &&
        (panel.state() != autoime::AiPanel::State::Preview ||
         ai_result_input_ != panel.input())) {
      if (panel.input().find_first_not_of(L" \t\r\n") != std::wstring::npos)
        RunAiAction(autoime::AiAction::kAsk);
      else {
        panel.SetStatus(L"请先输入问题或待处理文字");
        candidate_wnd_.RefreshAiPanel();
      }
    } else {
      panel.ActivateHit(autoime::HitAccept);
    }
    return true;
  }
  if (panel.focus_input() && panel.source() != autoime::AiSource::kVoicePreview)
    return RouteAiImeKey(key, apply);
  if (panel.HandleKey(key, apply)) return true;
  diag::Event("ai", "close_unhandled_key");
  if (apply) ClosePanel(true);
  return false;
}

bool CTextService::AiTargetValid() {
  auto& panel = candidate_wnd_.ai();
  if (!panel.visible()) return false;
  ComPtr<ITfContext> context(emoji_context_);
  if (!context || emoji_generation_ != generation_) {
    diag::Event("ai", "tv_gen");
    return false;
  }
  if (emoji_owner_ != GetFocus()) {
    diag::Event("ai", "tv_owner_focus");
    return false;
  }
  if (!CanUseFocusedEditor(context.Get())) {
    diag::Event("ai", "tv_canuse");
    return false;
  }
  if (emoji_candidate_version_ && panel.source() != autoime::AiSource::kCandidate &&
      (!composition_ || active_ctx_ != context.Get() ||
       emoji_candidate_version_ != candidate_version_)) {
    diag::Event("ai", "tv_cand_ver");
    return false;
  }
  if (emoji_classic_edit_) {
    HWND classic = emoji_classic_edit_;
    DWORD s = 0, e = 0;
    SendMessageW(classic, EM_GETSEL, reinterpret_cast<WPARAM>(&s),
                 reinterpret_cast<LPARAM>(&e));
    if (classic != ClassicEditWindowForTarget() || ClassicPassword(classic) ||
        s != emoji_start_ || e != emoji_end_) {
      diag::Event("ai", "tv_classic_sel");
      return false;
    }
    std::wstring slice;
    if (panel.source() != autoime::AiSource::kCandidate &&
        panel.source() != autoime::AiSource::kVoicePreview &&
        (!ReadClassicTextSlice(classic, s, e, &slice) || slice != ai_original_input_)) {
      diag::Event("ai", "tv_classic_text");
      return false;
    }
  }
  if (panel.source() == autoime::AiSource::kCandidate) {
    if (!composition_ || active_ctx_ != context.Get() ||
        !emoji_candidate_version_ || !rime_session_) {
      diag::Event("ai", "tv_cand_state");
      return false;
    }
    RimeEngine::Snapshot snap;
    if (!engine_.GetContext(rime_session_, &snap) ||
        snap.version != emoji_candidate_version_ ||
        snap.highlighted != ai_candidate_highlight_ || snap.highlighted < 0 ||
        static_cast<size_t>(snap.highlighted) >= snap.candidates.size() ||
        snap.candidates[snap.highlighted] != ai_original_input_) {
      diag::Event("ai", "tv_cand_snap");
      return false;
    }
  }
  const std::wstring expected = ai_original_input_;
  const bool is_candidate = panel.source() == autoime::AiSource::kCandidate;
  const HRESULT tv_hr = RunSyncEdit(context.Get(), client_id_, TF_ES_READ, [&](TfEditCookie ec) -> HRESULT {
    TF_SELECTION sel{};
    ULONG count = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &count)) ||
        count != 1 || !sel.range) {
      diag::Event("ai", "tv_getsel");
      return E_FAIL;
    }
    ComPtr<ITfRange> range;
    range.Attach(sel.range);
    if (IsSensitiveContext(context.Get())) {
      diag::Event("ai", "tv_scope");
      return E_ACCESSDENIED;
    }
    if (!emoji_classic_edit_ && emoji_selection_ && !SameEmojiSelection(ec)) {
      diag::Event("ai", "tv_same_sel");
      return S_FALSE;
    }
    if (!emoji_classic_edit_ && !is_candidate &&
        panel.source() != autoime::AiSource::kVoicePreview) {
      std::wstring cur_text;
      if (!ReadRangeText(ec, range.Get(), &cur_text) || cur_text != expected) {
        diag::Event("ai", "tv_text_diff");
        return S_FALSE;
      }
    }
    return S_OK;
  });
  return tv_hr == S_OK;
}

void CTextService::RunAiAction(autoime::AiAction action) {
  auto& panel = candidate_wnd_.ai();
  if (!panel.visible()) return;
  if (action == autoime::AiAction::kVoiceTidy &&
      panel.source() != autoime::AiSource::kVoicePreview)
    return;
  const std::wstring input_w = panel.input();
  const std::string input_utf8 = WideToUtf8Text(input_w);
  if (input_w.empty() || input_w.find_first_not_of(L" \t\r\n") == std::wstring::npos ||
      input_utf8.empty()) {
    panel.SetStatus(L"请输入要处理的文字或问题后再执行动作");
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  if (!AiTargetValid()) {
    diag::Event("ai", "run_target_invalid");
    CancelActiveAiJob();
    panel.ShowError(L"编辑目标已变化、只读或属敏感范围，未发送请求");
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  const auto settings = settings_.Get();
  if (panel.location() == autoime::AiLocation::kRemote && !settings.ai_remote_enabled) {
    panel.ShowError(L"远程处理未在输入设置中启用，未发送请求");
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  if (panel.source() == autoime::AiSource::kCandidate) {
    autoime::AiCandidateRead read;
    if (!engine_.ReadCompleteCandidate(rime_session_, emoji_candidate_version_,
                                       ai_candidate_highlight_, ai_original_input_,
                                       &read) ||
        read.status != autoime::AiCandidateStatus::kComplete ||
        read.text != ai_original_input_) {
      CancelActiveAiJob();
      panel.ShowError(L"候选覆盖或版本已失效，未发送请求");
      candidate_wnd_.RefreshAiPanel();
      return;
    }
  }
  CancelActiveAiJob();
  ++ai_epoch_;
  ai_last_action_ = action;
  ai_result_input_.clear();
  ai_result_epoch_ = 0;
  ai_accepted_once_ = false;
  autoime::AiRequest req;
  req.action = action;
  req.location = panel.location();
  req.input_utf8 = input_utf8;
  req.settings = settings;
  ai_request_id_ = ai_jobs_->Start(req);
  ai_jobs_->ForgetOther(ai_request_id_);
  diag::Event("ai", "run_started");
  panel.ShowRunning(panel.location() == autoime::AiLocation::kLocal
                        ? L"处理位置：正在核验本地模型端点…"
                        : L"处理位置：远程（已在设置中许可）");
  candidate_wnd_.RefreshAiPanel();
}

void CTextService::PollAi() {
  auto& panel = candidate_wnd_.ai();
  if (!panel.visible()) return;
  if (!AiTargetValid()) {
    diag::Event("ai", "close_poll_target_invalid");
    ClosePanel(true);
    return;
  }
  if (!ai_request_id_ || !ai_jobs_) return;
  autoime::AiResponse resp;
  if (!ai_jobs_->Poll(ai_request_id_, &resp)) return;
  ai_request_id_ = 0;
  if (resp.status != autoime::AiResultStatus::kOk) {
    const std::wstring extra = panel.source() == autoime::AiSource::kVoicePreview
        ? L"（Enter 或 Esc 返回原语音预览，仍可离线确认上屏）" : L"";
    panel.ShowError(autoime::AiStatusMessage(resp) + extra);
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  const std::wstring result_w = autoime::Utf8ToUtf16(resp.text_utf8);
  if (result_w.empty()) {
    panel.ShowError(L"模型返回空文本，已丢弃" +
                    (panel.source() == autoime::AiSource::kVoicePreview
                         ? std::wstring(L"（Enter 返回原语音预览）") : std::wstring()));
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  std::wstring loc = std::wstring(panel.location() == autoime::AiLocation::kLocal
                                      ? L"本地 " : L"远程 ") +
      autoime::Utf8ToUtf16(resp.endpoint) + L" · " +
      autoime::Utf8ToUtf16(resp.provider) + L"/" +
      autoime::Utf8ToUtf16(resp.served_model);
  panel.ShowResult(result_w, loc);
  if (ai_last_action_ == autoime::AiAction::kVoiceTidy &&
      panel.source() == autoime::AiSource::kVoicePreview) {
    const auto diff = autoime::BuildVoiceDiffSummary(panel.input(), result_w);
    panel.SetDiffDisplay(L"整理稿：\n" + result_w + L"\n\n" + diff.text);
  }
  ai_result_input_ = panel.input();
  ai_result_epoch_ = ai_epoch_;
  candidate_wnd_.RefreshAiPanel();
}

void CTextService::CopyAiResult(bool close_after) {
  auto& panel = candidate_wnd_.ai();
  if (!panel.visible()) return;
  const std::wstring& text = panel.result().empty() ? panel.input() : panel.result();
  if (text.empty()) return;
  if (CopyWideToClipboard(text)) {
    panel.SetStatus(L"已复制到剪贴板（未写入编辑器）");
    if (close_after) {
      ai_accepted_once_ = true;
      ClosePanel(true);
      return;
    }
    candidate_wnd_.RefreshAiPanel();
  }
}

void CTextService::ToggleAiLocation() {
  auto& panel = candidate_wnd_.ai();
  if (!panel.visible()) return;
  const autoime::AiLocation next = panel.location() == autoime::AiLocation::kLocal
                                       ? autoime::AiLocation::kRemote
                                       : autoime::AiLocation::kLocal;
  if (next == autoime::AiLocation::kRemote && !settings_.Get().ai_remote_enabled) {
    diag::Event("ai", "loc_denied");
    panel.SetStatus(L"远程处理未在「输入设置」中启用，保持仅本地");
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  CancelActiveAiJob();
  ++ai_epoch_;
  ai_result_input_.clear();
  diag::Event("ai", "loc_toggled");
  panel.SetLocation(next, next == autoime::AiLocation::kLocal
                              ? L"处理位置：本地（仅核验通过的本地模型端点）"
                              : L"处理位置：远程（用户已在设置中许可）");
  panel.SetReadyStatus(L"位置已切换；选择动作后按新位置发送");
  candidate_wnd_.RefreshAiPanel();
}

void CTextService::AcceptAiResult(bool explicit_insert) {
  auto& panel = candidate_wnd_.ai();
  if (!panel.visible() || panel.state() != autoime::AiPanel::State::Preview ||
      panel.result().empty() || ai_accepted_once_ || ai_applying_)
    return;
  if (ai_result_input_ != panel.input() || ai_result_epoch_ != ai_epoch_) {
    panel.SetStatus(L"输入已变化，请重新执行动作后再确认");
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  const std::wstring result = panel.result();
  if (panel.source() == autoime::AiSource::kVoicePreview && !explicit_insert) {
    const std::wstring original = voice_preview_backup_original_.empty()
        ? ai_original_input_ : voice_preview_backup_original_;
    ai_accepted_once_ = true;
    voice_preview_backup_valid_ = false;
    CloseAiResources();
    candidate_wnd_.ReturnToVoicePreview(result, original);
    emoji_confirm_vk_ = VK_RETURN;
    return;
  }
  if (!explicit_insert &&
      (ai_last_action_ == autoime::AiAction::kAsk ||
       panel.source() == autoime::AiSource::kQuestion)) {
    // Ask is read-only by default: Enter copies, never touches the document.
    diag::Event("ai", "accept_copy");
    CopyAiResult(true);
    return;
  }
  if (!AiTargetValid()) {
    diag::Event("ai", "accept_target_invalid");
    CancelActiveAiJob();
    panel.ShowError(L"目标已变化，已取消本次写入");
    candidate_wnd_.RefreshAiPanel();
    return;
  }
  if (panel.source() == autoime::AiSource::kCandidate) {
    autoime::AiCandidateRead read;
    if (!engine_.ReadCompleteCandidate(rime_session_, emoji_candidate_version_,
                                       ai_candidate_highlight_, ai_original_input_,
                                       &read) ||
        read.status != autoime::AiCandidateStatus::kComplete ||
        read.text != ai_original_input_) {
      CancelActiveAiJob();
      panel.ShowError(L"候选状态已变化，未写入");
      candidate_wnd_.RefreshAiPanel();
      return;
    }
  }
  ComPtr<ITfContext> context(emoji_context_);
  if (!context) return;
  struct ApplyingGuard {
    bool& flag;
    explicit ApplyingGuard(bool& f) : flag(f) { flag = true; }
    ~ApplyingGuard() { flag = false; }
  } applying_guard(ai_applying_);

  HRESULT hr = E_FAIL;
  bool replaced_unverified = false;
  if (composition_) {
    hr = FinalizeComposition(context.Get(), result);
    if (SUCCEEDED(hr)) {
      // Never select the Rime candidate and never ConfirmCommit: drop the
      // engine composition directly so neither original nor AI text is learned.
      engine_.ClearComposition(rime_session_);
      engine_composing_ = false;
      candidate_version_ = 0;
      candidate_count_ = 0;
    }
  } else if (emoji_classic_edit_ && emoji_classic_edit_ == ClassicEditWindowForTarget() &&
                 !ClassicPassword(emoji_classic_edit_)) {
    HWND classic = emoji_classic_edit_;
    DWORD s = 0, e = 0;
    SendMessageW(classic, EM_GETSEL, reinterpret_cast<WPARAM>(&s),
                 reinterpret_cast<LPARAM>(&e));
    std::wstring cur;
    if (s == emoji_start_ && e == emoji_end_ &&
        ReadClassicTextSlice(classic, s, e, &cur) && cur == ai_original_input_) {
      SendMessageW(classic, EM_SETSEL, static_cast<WPARAM>(s), static_cast<LPARAM>(e));
      SendMessageW(classic, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(result.c_str()));
      replaced_unverified = true;
      DWORD cs = 0, ce = 0;
      SendMessageW(classic, EM_GETSEL, reinterpret_cast<WPARAM>(&cs),
                   reinterpret_cast<LPARAM>(&ce));
      std::wstring written;
      hr = (cs == ce && cs == s + result.size() &&
            ReadClassicTextSlice(classic, s, s + static_cast<DWORD>(result.size()), &written) &&
            written == result) ? S_OK : E_FAIL;
      if (SUCCEEDED(hr)) replaced_unverified = false;
    }
  } else if (emoji_selection_) {
    const std::wstring expected = ai_original_input_;
    hr = RunSyncEdit(context.Get(), client_id_, TF_ES_READWRITE,
                     [&](TfEditCookie ec) -> HRESULT {
      if (!SameEmojiSelection(ec)) return E_ABORT;
      ComPtr<ITfRange> span;
      if (FAILED(emoji_selection_->Clone(span.GetAddressOf())) || !span) return E_FAIL;
      std::wstring before_text;
      if (!ReadRangeText(ec, span.Get(), &before_text) || before_text != expected)
        return E_ABORT;
      const HRESULT set_hr = span->SetText(ec, 0, result.c_str(),
                                           static_cast<LONG>(result.size()));
      if (FAILED(set_hr)) return set_hr;
      span->Collapse(ec, TF_ANCHOR_END);
      TF_SELECTION sel{};
      sel.range = span.Get();
      sel.style.ase = TF_AE_END;
      sel.style.fInterimChar = FALSE;
      // Text is already replaced; caret placement failure is not a zero write.
      (void)context->SetSelection(ec, 1, &sel);
      return S_OK;
    });
  }
  diag::Event("ai", SUCCEEDED(hr) ? "accept_write_ok" : "accept_write_fail");
  if (SUCCEEDED(hr)) {
    ai_accepted_once_ = true;
    emoji_confirm_vk_ = VK_RETURN;
    ClosePanel(false);
  } else {
    if (replaced_unverified) {
      ai_accepted_once_ = true;
      emoji_confirm_vk_ = VK_RETURN;
      panel.ShowError(L"替换已执行但回读不一致，请核对正文（已禁止重复写入）");
      candidate_wnd_.RefreshAiPanel();
    } else if (composition_ && active_ctx_ == context.Get()) {
      ClosePanel(false);
      RefreshCandidateWindow(context.Get());
      ShowModeHint(context.Get(), L"写入未生效，已保留原组合");
    } else {
      panel.ShowError(L"写入未生效，已保留原稿");
      candidate_wnd_.RefreshAiPanel();
    }
  }
}

void CTextService::RefreshCandidateWindow(ITfContext* pic) {
  if (!pic || candidate_wnd_.PanelVisible()) return;
  RimeEngine::Snapshot snap;
  const bool have_composition =
      engine_.GetContext(rime_session_, &snap) && !snap.candidates.empty();
  if (!have_composition) {
    candidate_wnd_.Hide();
    return;
  }
  ShowCandidatePage(pic, snap);
}

void CTextService::ShowCandidatePage(ITfContext* pic, const RimeEngine::Snapshot& snap) {
  if (candidate_wnd_.PanelVisible()) return;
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
  RimeEngine::Snapshot show_snap = snap;
  if (neural_view_.active()) {
    if (!neural_view_.MapSlot(0, snap.version, generation_)) {
      InvalidateNeuralView();
      show_snap = snap;
    } else {
      const size_t take = (std::min)(snap.candidates.size(), neural_view_.items().size());
      show_snap.candidates.clear();
      show_snap.labels.clear();
      show_snap.comments.clear();
      for (size_t i = 0; i < take; ++i) {
        show_snap.candidates.push_back(autoime::Utf8ToUtf16(neural_view_.items()[i].id.text));
        show_snap.labels.push_back(std::to_wstring(i + 1));
        show_snap.comments.push_back(L"");
      }
      show_snap.highlighted = show_snap.candidates.empty() ? 0 :
          (std::min)(show_snap.candidates.size() - 1, static_cast<size_t>(show_snap.highlighted < 0 ? 0 : show_snap.highlighted));
    }
  }
  native_display_count_ = show_snap.candidates.size();
  if (neural_has_sug_ && neural_sug_item_.id.version == snap.version) {
    show_snap.candidates.push_back(autoime::Utf8ToUtf16(neural_sug_item_.id.text));
    show_snap.labels.push_back(L"F6");
    show_snap.comments.push_back(neural_sug_is_prediction_ ? L"预测" : L"建议");
  }
  candidate_version_ = 0;
  candidate_count_ = 0;
  if (candidate_wnd_.EnsureCreated(focus_wnd)) {
    candidate_wnd_.Show(show_snap, caret);
  } else {
    candidate_wnd_.Hide();
  }
  if (!candidate_wnd_.visible()) return;
  candidate_version_ = snap.version;
  candidate_generation_ = generation_;
  candidate_count_ = show_snap.candidates.size();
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
    SelectChoice(page_index, version);
    return;
  }
  ApplySelectedCandidate(page_index, version);
}

void CTextService::ToggleSegmentAt(uint64_t version) {
  InvalidateNeuralView();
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
  if (neural_has_sug_ && page_index == static_cast<int>(native_display_count_) &&
      version == candidate_version_) {
    const auto sug = neural_sug_item_;
    const bool pred = neural_sug_is_prediction_;
    if (pred) return AdoptNeuralPrediction(sug.id.text, version);
    return ApplySelectedNeuralIdentity(sug.id, version, suffix);
  }
  if (neural_view_.active()) {
    const size_t view_n = neural_view_.items().size();
    if (page_index >= 0 && static_cast<size_t>(page_index) < view_n &&
        static_cast<size_t>(page_index) < native_display_count_) {
      const autoime::NeuralViewItem* vi = neural_view_.MapSlot(static_cast<size_t>(page_index), version, generation_);
      if (vi && !vi->is_prediction) return ApplySelectedNeuralIdentity(vi->id, version, suffix);
      if (vi && vi->is_prediction) return AdoptNeuralPrediction(vi->id.text, version);
      InvalidateNeuralView();
      RedrawNeuralCandidateWindow();
      return false;
    }
    // Any unmapped click/index on a reranked view refuses rather than choosing native slot.
    InvalidateNeuralView();
    RedrawNeuralCandidateWindow();
    return false;
  }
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
      if (NeuralEnabled() && rime_session_ && !commit_utf8.empty() && !neural_applying_prediction_) {
        if (engine_.NeuralSetContext(rime_session_, false, commit_utf8)) {
          neural_context_live_ = true;
          neural_context_chars_ += autoime::NeuralUtf8CharCount(commit_utf8);
          ++neural_context_epoch_;
        }
      }
    } else {
      if (rime_session_) engine_.ForgetCommit(rime_session_, commit_utf8);
      ClearNeuralContextAndView();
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
    ClearNeuralContextAndView();
    ClosePanel();
    emoji_confirm_vk_ = 0;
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

bool CTextService::LookupKey(ITfContext* context, const KeyEvent& key, bool apply) {
  if (!autoime::IsLookupShortcutChord(
          static_cast<unsigned>(key.vk), key.mods.ctrl, key.mods.shift,
          key.mods.alt, key.mods.win, key.repeat))
    return false;
  // Active composition (preedit/candidates) belongs to the IME input chain:
  // same pass-through decision in Test and Down, zero engine touch.
  if (composition_ || !CanUseFocusedEditor(context)) {
    if (apply) ImeLog("lookup_handoff status=restricted_or_comp");
    return false;
  }
  // Both Test and Down eat an idle non-restricted chord; OnTestKeyDown has no side effects.
  if (!apply || key.repeat) return true;
  router_.ObserveExternalChord();
  return OpenQuickLookupFromContext(context);
}

bool CTextService::OpenQuickLookupFromContext(ITfContext* context) {
  if (!context) return false;
  CancelVocabularyLearning();
  const uint64_t now_tick = GetTickCount64();
  if (lookup_last_launch_tick_ != 0 && now_tick - lookup_last_launch_tick_ < 200) {
    ImeLog("lookup_handoff status=debounced tick=%llu", (unsigned long long)now_tick);
    return true;
  }

  std::wstring selection;
  const HRESULT hr = RunSyncEdit(context, client_id_, TF_ES_READ,
                                 [&](TfEditCookie ec) -> HRESULT {
    TF_SELECTION sel{};
    ULONG fetched = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) ||
        fetched != 1 || !sel.range)
      return S_FALSE;
    ComPtr<ITfRange> range;
    range.Attach(sel.range);
    wchar_t chunk[512];
    LONG offset = 0;
    for (int i = 0; i < 4; ++i) {
      ULONG got = 0;
      if (FAILED(range->GetText(ec, offset, chunk, 512, &got))) return E_FAIL;
      selection.append(chunk, static_cast<size_t>(got));
      if (got < 512) break;
      offset += static_cast<LONG>(got);
    }
    return S_OK;
  });

  // Classic Win32/WinForms Edit controls expose selection reliably via EM_GETSEL;
  // TSF GetSelection on their composition buffer may report an empty range.
  HWND classic_sel_hwnd = ClassicEditWindowForTarget();
  bool have_classic_text = false;
  if (classic_sel_hwnd) {
    DWORD sel_start = 0, sel_end = 0;
    SendMessageW(classic_sel_hwnd, EM_GETSEL, reinterpret_cast<WPARAM>(&sel_start),
                 reinterpret_cast<LPARAM>(&sel_end));
    if (sel_end > sel_start && sel_end - sel_start <= 2048) {
      std::wstring classic_text;
      if (ReadClassicTextSlice(classic_sel_hwnd, sel_start, sel_end, &classic_text)) {
        selection = classic_text;
        have_classic_text = true;
      }
    }
  }
  const bool read_ok = (hr == S_OK) || have_classic_text;

  HWND origin_hwnd = nullptr;
  ComPtr<ITfContextView> view;
  if (SUCCEEDED(context->GetActiveView(&view)) && view) {
    view->GetWnd(&origin_hwnd);
  }
  if (!origin_hwnd) origin_hwnd = GetForegroundWindow();
  if (origin_hwnd) {
    HWND root_hwnd = GetAncestor(origin_hwnd, GA_ROOT);
    if (root_hwnd) origin_hwnd = root_hwnd;
  }

  const autoime::LookupBridgeConfig cfg = autoime::ResolveLookupBridgeConfig();
  const autoime::LookupBridgeDecision decision = autoime::PrepareLookupBridge(
      read_ok ? selection : std::wstring(), !read_ok, cfg);
  if (decision.status != autoime::LookupStatus::kOk) {
    ImeLog("lookup_handoff status=local_reject gate=%d tick=%llu",
           static_cast<int>(decision.status), (unsigned long long)GetTickCount64());
    return true;
  }
  if (!autoime::LaunchLookupBridgeAsync(decision.text_utf8, origin_hwnd, cfg,
                                        autoime::LookupEpochMsNow())) {
    ImeLog("lookup_handoff status=launch_failed");
    return true;
  }
  lookup_last_launch_tick_ = now_tick;
  ImeLog("lookup_handoff status=launched bytes=%zu tick=%llu", decision.text_utf8.size(), (unsigned long long)now_tick);
  return true;
}

STDMETHODIMP CTextService::OnTestKeyDown(ITfContext* pic, WPARAM wParam,
                                         LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  if (LookupKey(pic, key, false)) { *pfEaten = TRUE; return S_OK; }
  if (EmojiKey(pic, key, false)) { *pfEaten = TRUE; return S_OK; }
  if (NeuralSuggestionKey(pic, key, false)) { *pfEaten = TRUE; return S_OK; }
  ObserveChoiceKey(pic, key);
  current_ctx_ = pic;
  const RouteDecision decision = router_.OnTestKeyDown(key, generation_);
  if (!decision.eat && EnglishSelectionKey(pic, key, false)) {
    *pfEaten = TRUE;
    return S_OK;
  }
  if (!decision.eat) {
    // Some hosts only call Test for a key they will insert themselves. The
    // bounded state machine therefore arms on Test and verifies the actual
    // host edit on its post-input timer; the matching Down (when present) is
    // de-duplicated instead of counting the same physical key twice.
    ObserveEnglishKey(pic, key);
    ObserveVocabularyKey(pic, key, true);
  }
  *pfEaten = decision.eat ? TRUE : FALSE;
  return S_OK;
}

STDMETHODIMP CTextService::OnKeyDown(ITfContext* pic, WPARAM wParam,
                                     LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  if (LookupKey(pic, key, true)) {
    CancelVocabularyLearning();
    *pfEaten = TRUE;
    return S_OK;
  }
  if (EmojiKey(pic, key, true)) {
    CancelVocabularyLearning();
    *pfEaten = TRUE;
    return S_OK;
  }
  if (NeuralSuggestionKey(pic, key, true)) {
    CancelVocabularyLearning();
    *pfEaten = TRUE;
    return S_OK;
  }
  ObserveChoiceKey(pic, key);
  current_ctx_ = pic;
  const RouteDecision decision = router_.OnKeyDown(key, generation_);
  if (!decision.eat && EnglishSelectionKey(pic, key, true)) {
    *pfEaten = TRUE;
    return S_OK;
  }
  if (!decision.eat) {
    const KeyEvent& armed = vocabulary_test_key_;
    const bool same_physical_key =
        vocabulary_test_pending_ && vocabulary_test_generation_ == generation_ &&
        armed.vk == key.vk && armed.mods.shift == key.mods.shift &&
        armed.mods.ctrl == key.mods.ctrl && armed.mods.alt == key.mods.alt &&
        armed.mods.win == key.mods.win && armed.repeat == key.repeat;
    vocabulary_test_pending_ = false;
    ObserveEnglishKey(pic, key);
    if (!same_physical_key) ObserveVocabularyKey(pic, key);
  }
  *pfEaten = decision.eat ? TRUE : FALSE;
  return S_OK;
}

STDMETHODIMP CTextService::OnTestKeyUp(ITfContext* pic, WPARAM wParam,
                                       LPARAM lParam, BOOL* pfEaten) {
  *pfEaten = FALSE;
  if (!pic) return S_OK;
  current_ctx_ = pic;
  const KeyEvent key = MakeKeyEvent(wParam, lParam);
  if (emoji_confirm_vk_ && key.vk == emoji_confirm_vk_) {
    emoji_confirm_vk_ = 0;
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
  if (emoji_confirm_vk_ && key.vk == emoji_confirm_vk_) {
    emoji_confirm_vk_ = 0;
    *pfEaten = TRUE;
    return S_OK;
  }
  router_.OnKeyUp(key, generation_);
  return S_OK;
}

STDMETHODIMP CTextService::OnPreservedKey(ITfContext* context, REFGUID command,
                                          BOOL* pfEaten) {
  if (!IsEqualGUID(command, kEnglishSelectionGuid))
    CancelVocabularyLearning();
  if (IsEqualGUID(command, kLookupKeyId)) {
    router_.ObserveExternalChord();
    const bool alt_win = (GetKeyState(VK_MENU) & 0x8000) ||
                         (GetKeyState(VK_LWIN) & 0x8000) ||
                         (GetKeyState(VK_RWIN) & 0x8000);
    *pfEaten = FALSE;
    if (!alt_win && !composition_ && CanUseFocusedEditor(context)) {
      *pfEaten = OpenQuickLookupFromContext(context) ? TRUE : FALSE;
    } else if (context) {
      ImeLog("lookup_handoff status=restricted_or_comp");
    }
    return S_OK;
  }
  if (IsEqualGUID(command, kAiKeyId)) {
    router_.ObserveExternalChord();
    const bool alt_win = (GetKeyState(VK_MENU) & 0x8000) ||
                         (GetKeyState(VK_LWIN) & 0x8000) ||
                         (GetKeyState(VK_RWIN) & 0x8000);
    *pfEaten = FALSE;
    if (!alt_win && CanUseFocusedEditor(context)) {
      if (candidate_wnd_.ai().visible()) {
        ClosePanel(true);
        *pfEaten = TRUE;
      } else {
        *pfEaten = OpenAi(context) ? TRUE : FALSE;
      }
    }
    return S_OK;
  }
  if (IsEqualGUID(command, kSymbolKeyId)) {
    router_.ObserveExternalChord();
    *pfEaten = !(GetKeyState(VK_MENU) & 0x8000) &&
               !(GetKeyState(VK_LWIN) & 0x8000) &&
               !(GetKeyState(VK_RWIN) & 0x8000) &&
               (candidate_wnd_.symbol().visible() || OpenSymbol(context));
    return S_OK;
  }
  const int index = static_cast<int>(settings_.Get().emoji_shortcut) - 1;
  if (index >= 0 && IsEqualGUID(command, kEmojiKeyIds[index])) {
    router_.ObserveExternalChord();
    *pfEaten = !(GetKeyState(VK_MENU) & 0x8000) &&
               !(GetKeyState(VK_LWIN) & 0x8000) &&
               !(GetKeyState(VK_RWIN) & 0x8000) &&
               (candidate_wnd_.emoji().visible() || OpenEmoji(context));
    return S_OK;
  }
  if (IsEqualGUID(command, kEmojiKeyIds[1])) {
    router_.ObserveExternalChord();
    *pfEaten = !(GetKeyState(VK_MENU) & 0x8000) &&
               !(GetKeyState(VK_LWIN) & 0x8000) &&
               !(GetKeyState(VK_RWIN) & 0x8000) &&
               (candidate_wnd_.voice().visible() || VoiceAction(context));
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
  ClosePanel();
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

bool CTextService::NeuralEnabled() {
  if (neural_enabled_override_ >= 0) return neural_enabled_override_ == 1;
  if (!neural_enabled_init_) {
    neural_enabled_init_ = true;
    char buf[16]{};
    const DWORD n = GetEnvironmentVariableA("AUTOIME_NEURAL_ENABLE", buf, sizeof(buf));
    neural_enabled_cached_ = n == 1 && buf[0] == '1';
  }
  return neural_enabled_cached_ && neural_supported_;
}

void CTextService::InvalidateNeuralView() {
  neural_view_.Invalidate();
  neural_has_sug_ = false;
  neural_sug_is_prediction_ = false;
  neural_job_id_ = 0;
  neural_req_version_ = 0;
  ++neural_input_epoch_;
}

void CTextService::ClearNeuralContextAndView() {
  InvalidateNeuralView();
  ++neural_context_epoch_;
  neural_context_chars_ = 0;
  if (rime_session_ && NeuralEnabled() && neural_context_live_) {
    engine_.NeuralSetContext(rime_session_, true, "");
    neural_context_live_ = false;
  }
}

void CTextService::RedrawNeuralCandidateWindow() {
  if (!rime_session_ || !active_ctx_) return;
  RimeEngine::Snapshot snap;
  if (engine_.GetContext(rime_session_, &snap) && !snap.candidates.empty()) {
    candidate_version_ = snap.version;
    candidate_generation_ = generation_;
    candidate_count_ = snap.candidates.size();
    // Temporarily hide-free direct Show via ShowCandidatePage when no panel open.
    if (!candidate_wnd_.PanelVisible()) {
      ShowCandidatePage(active_ctx_, snap);
    }
  }
}

bool CTextService::ApplySelectedNeuralIdentity(const autoime::NativeCandidateIdentity& id,
                                               uint64_t version,
                                               const std::wstring& suffix) {
  if (!EnsureEngine() || !rime_session_) return false;
  if (version == 0 || version != candidate_version_ || candidate_generation_ != generation_ ||
      !active_ctx_ || IsSensitiveContext(active_ctx_)) {
    InvalidateNeuralView();
    return false;
  }
  autoime::NeuralSelectStatus st = autoime::NeuralSelectStatus::kUnavailable;
  if (!engine_.SelectNeuralCandidate(rime_session_, 1, id, &st) ||
      st != autoime::NeuralSelectStatus::kSelected) {
    InvalidateNeuralView();
    RedrawNeuralCandidateWindow();
    return false;
  }
  InvalidateNeuralView();
  bool has_commit = false;
  uint64_t segment_token = 0;
  const std::string commit = engine_.TakeCommit(rime_session_, &has_commit,
                                               nullptr, &segment_token);
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap)) snap = RimeEngine::Snapshot{};
  engine_composing_ = snap.is_composing || !snap.candidates.empty();
  bool disabled = false;
  engine_.GetStatus(rime_session_, &ascii_mode_, &disabled);
  ITfContext* ctx = active_ctx_ ? active_ctx_ : current_ctx_;
  ApplyCompositionState(ctx, has_commit, commit, snap, segment_token, suffix);
  return true;
}

bool CTextService::AdoptNeuralPrediction(const std::string& pred_utf8,
                                         uint64_t expected_version) {
  if (!rime_session_ || pred_utf8.empty() || !active_ctx_ || !neural_has_sug_ ||
      !neural_sug_is_prediction_ || neural_sug_item_.id.text != pred_utf8 ||
      neural_sug_item_.id.version != expected_version ||
      expected_version == 0 || expected_version != candidate_version_ ||
      candidate_generation_ != generation_ || IsSensitiveContext(active_ctx_)) {
    return false;
  }
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap) || snap.version != expected_version) {
    InvalidateNeuralView();
    return false;
  }
  ITfContext* ctx = active_ctx_;
  ctx->AddRef();
  neural_applying_prediction_ = true;
  const HRESULT hr = FinalizeComposition(ctx, autoime::Utf8ToUtf16(pred_utf8));
  neural_applying_prediction_ = false;
  if (SUCCEEDED(hr)) {
    engine_.ClearComposition(rime_session_);
    engine_composing_ = false;
    // Explicitly confirmed text enters in-memory context only, never user dictionary.
    if (engine_.NeuralSetContext(rime_session_, false, pred_utf8)) {
      neural_context_live_ = true;
      neural_context_chars_ += autoime::NeuralUtf8CharCount(pred_utf8);
      ++neural_context_epoch_;
    }
  }
  InvalidateNeuralView();
  ctx->Release();
  return SUCCEEDED(hr);
}

bool CTextService::OfferNeuralPrediction(const std::string& pred_utf8,
                                         uint64_t expected_version,
                                         uint32_t pause_ms) {
  if (!NeuralEnabled() || !rime_session_ || expected_version == 0 ||
      expected_version != candidate_version_ || candidate_generation_ != generation_ ||
      !active_ctx_ || IsSensitiveContext(active_ctx_)) {
    return false;
  }
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap) || snap.version != expected_version ||
      snap.segment_local || snap.segment_prefix_end != 0) {
    return false;
  }
  std::string code;
  for (unsigned char ch : snap.preedit_utf8) {
    if (ch >= 'a' && ch <= 'z') code.push_back(static_cast<char>(ch));
    else if (ch == ' ' || ch == '\'') continue;
    else return false;
  }
  autoime::NeuralPool pool;
  if (!engine_.EnumerateNeuralPool(rime_session_, &pool) ||
      pool.status != autoime::NeuralPoolStatus::kOk || pool.version != expected_version) {
    return false;
  }
  bool pm = false;
  if (!engine_.VerifyNeuralPredictionPinyin(rime_session_, code, pred_utf8, &pm)) return false;
  const bool ctx_present = neural_context_chars_ > 0;
  const bool eligible = autoime::PredictionEligible(
      true, true, false, pause_ms, ctx_present ? std::string("x") : std::string(),
      code, pm, true);
  if (!eligible || !autoime::IsCleanPredictionText(pred_utf8, 2) ||
      autoime::IsPredictionDuplicate(pred_utf8, pred_utf8, pool)) {
    return false;
  }
  autoime::NeuralViewItem item;
  item.id.version = expected_version;
  item.id.text = pred_utf8;
  item.id.end_pos = pool.input_len;
  item.is_prediction = true;
  neural_view_.SetSuggestionSlot(item, expected_version);
  neural_sug_item_ = item;
  neural_has_sug_ = true;
  neural_sug_is_prediction_ = true;
  RedrawNeuralCandidateWindow();
  return true;
}

bool CTextService::ForgetNeuralSlot(int index, uint64_t version) {
  auto do_forget = [&](const autoime::NativeCandidateIdentity& target) -> bool {
    InvalidateNeuralView();
    autoime::NeuralSelectStatus st = autoime::NeuralSelectStatus::kUnavailable;
    const bool ok = engine_.SelectNeuralCandidate(rime_session_, 2, target, &st) &&
                    st == autoime::NeuralSelectStatus::kForgot;
    RedrawNeuralCandidateWindow();
    return ok;
  };
  if (!neural_view_.active()) {
    if (neural_has_sug_ && index == static_cast<int>(native_display_count_) &&
        !neural_sug_is_prediction_ && version == candidate_version_) {
      return do_forget(neural_sug_item_.id);
    }
    return engine_.ForgetLearnedCandidate(rime_session_, static_cast<size_t>(index), version);
  }
  // Active view: rendered view rows are [0, native_display_count_), and the
  // optional suggestion row sits exactly at native_display_count_ (never
  // view_n, which may include off-page pool items not drawn on screen).
  const size_t display_n = (std::min)(neural_view_.items().size(), native_display_count_);
  if (neural_has_sug_ && index == static_cast<int>(display_n)) {
    if (neural_sug_is_prediction_ || version != candidate_version_) {
      RedrawNeuralCandidateWindow();
      return false;  // prediction suggestions have no native learning to forget
    }
    return do_forget(neural_sug_item_.id);
  }
  const autoime::NeuralViewItem* vi =
      (index >= 0 && static_cast<size_t>(index) < display_n && version == candidate_version_)
          ? neural_view_.MapSlot(static_cast<size_t>(index), version, generation_) : nullptr;
  if (!vi || vi->is_prediction) {
    InvalidateNeuralView();
    RedrawNeuralCandidateWindow();
    return false;
  }
  const auto target = vi->id;
  return do_forget(target);
}

bool CTextService::NeuralSuggestionKey(ITfContext* context, const KeyEvent& key,
                                       bool apply) {
  if (key.vk != VK_F6 || key.mods.shift || key.mods.ctrl || key.mods.alt || key.mods.win)
    return false;
  if (!NeuralEnabled() || !rime_session_ || !composition_ || !active_ctx_ ||
      candidate_generation_ != generation_ || IsSensitiveContext(active_ctx_)) {
    return false;
  }
  RimeEngine::Snapshot snap;
  if (!neural_has_sug_ || !engine_.GetContext(rime_session_, &snap) ||
      snap.version != candidate_version_ || snap.version != neural_sug_item_.id.version) {
    neural_has_sug_ = false;
    return false;
  }
  if (!apply) return true;
  if (key.repeat) return true;
  const auto sug = neural_sug_item_;
  const bool pred = neural_sug_is_prediction_;
  const uint64_t ver = candidate_version_;
  if (pred) (void)AdoptNeuralPrediction(sug.id.text, ver);
  else (void)ApplySelectedNeuralIdentity(sug.id, ver);
  (void)context;
  return true;
}

void CTextService::PollNeural() {
  if (!NeuralEnabled()) {
    if (neural_view_.active() || neural_has_sug_ || neural_job_id_) {
      InvalidateNeuralView();
      RedrawNeuralCandidateWindow();
    }
    return;
  }
  if (!neural_supported_) return;
  if (!rime_session_ || !composition_ || !active_ctx_ ||
      IsSensitiveContext(active_ctx_) || candidate_generation_ != generation_) {
    if (active_ctx_ && IsSensitiveContext(active_ctx_)) ClearNeuralContextAndView();
    else InvalidateNeuralView();
    return;
  }
  RimeEngine::Snapshot snap;
  if (!engine_.GetContext(rime_session_, &snap) || snap.candidates.empty()) {
    InvalidateNeuralView();
    return;
  }
  const uint64_t cur_version = snap.version;

  if (neural_job_id_ != 0) {
    autoime::NeuralJobResult jr;
    if (!engine_.NeuralRerankPoll(rime_session_, neural_job_id_, neural_req_version_, &jr)) {
      InvalidateNeuralView();
      RedrawNeuralCandidateWindow();
      return;
    }
    neural_poll_diag_poll_status_ = static_cast<int>(jr.status);
    neural_poll_diag_view_count_ = jr.view.size();
    if (jr.status == autoime::NeuralRerankStatus::kPending) return;
    neural_job_id_ = 0;
    if (jr.status == autoime::NeuralRerankStatus::kReady) {
      std::vector<autoime::NeuralViewItem> vitems;
      for (const auto& vc : jr.view) {
        autoime::NeuralViewItem it;
        it.id = vc.id;
        it.id.version = neural_req_version_;
        it.is_prediction = false;
        vitems.push_back(it);
      }
      const auto res = neural_view_.Complete(
          neural_request_id_, neural_req_version_, neural_context_epoch_, cur_version,
          generation_, neural_input_epoch_, snap.page_no, snap.highlighted, vitems,
          nullptr, false);
      if (res == autoime::ViewApplyResult::kAppliedView) {
        // Active reranked view replaces the page; independent suggestion slot is
        // only for late kSuggestionOnly results and explicit predictions.
        neural_view_.ClearSuggestionSlot();
        RedrawNeuralCandidateWindow();
      }
    } else if (jr.status == autoime::NeuralRerankStatus::kSuggestionOnly && jr.has_suggestion) {
      autoime::NeuralViewItem s;
      s.id = jr.suggestion.id;
      s.id.version = neural_req_version_;
      neural_view_.SetSuggestionSlot(s, cur_version);
      RedrawNeuralCandidateWindow();
    } else {
      // Stale/failed/timeout/disabled/model fault: keep or restore original native page.
      if (neural_view_.active() || jr.status == autoime::NeuralRerankStatus::kDisabled ||
          jr.status == autoime::NeuralRerankStatus::kMissingOrCorrupt ||
          jr.status == autoime::NeuralRerankStatus::kTimeout ||
          jr.status == autoime::NeuralRerankStatus::kFailed) {
        InvalidateNeuralView();
        RedrawNeuralCandidateWindow();
      }
    }
    // Sync suggestion mirror from model suggestion slot.
    if (const auto* ms = neural_view_.suggestion()) {
      if (ms->id.version == cur_version) {
        neural_sug_item_ = *ms;
        neural_has_sug_ = true;
        neural_sug_is_prediction_ = ms->is_prediction;
      } else {
        neural_has_sug_ = false;
      }
    } else {
      neural_has_sug_ = false;
    }
    return;
  }

  if (!neural_view_.active() && !neural_has_sug_ &&
      snap.version != neural_last_attempt_version_ && snap.is_composing &&
      !snap.segment_local && snap.segment_prefix_end == 0) {
    neural_last_attempt_version_ = snap.version;
    neural_req_version_ = snap.version;
    neural_request_id_ = ++neural_client_token_;
    neural_view_.BeginRequest(neural_request_id_, snap.version, generation_,
                              neural_input_epoch_, neural_context_epoch_, snap.page_no,
                              snap.highlighted);
    autoime::NeuralRerankStatus st = autoime::NeuralRerankStatus::kDisabled;
    uint64_t jid = 0;
    if (!engine_.NeuralRerankRequest(rime_session_, snap.version, neural_request_id_,
                                     &st, &jid)) {
      neural_poll_diag_req_status_ = -1;
      neural_view_.Invalidate();
      return;
    }
    neural_poll_diag_req_status_ = static_cast<int>(st);
    if (st == autoime::NeuralRerankStatus::kUnsupported) {
      neural_supported_ = false;
      neural_view_.Invalidate();
      return;
    }
    if (st == autoime::NeuralRerankStatus::kPending && jid != 0) {
      neural_job_id_ = jid;
    } else {
      neural_view_.Invalidate();
    }
  }
}
