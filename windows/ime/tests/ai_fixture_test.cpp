// PLAN-026 F4 assistant fixture cases: ai_actions, ai_routing, ai_commit.
// Runs against prebuilt Debug binaries only (no compilation in test bodies).
// Uses isolated profiles/settings and cleans up all spawned children/windows.
#include "../ime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <inputscope.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <wrl/client.h>

#include "ai_provider_fixture.h"
#include "../../engine/ai_assistant.h"
#include "../../../core/protocol.h"
#include "../edit_model.h"

using Microsoft::WRL::ComPtr;

std::string AiFixtureResourcesDir();
std::string AiFixtureExeDir();
std::string AiFixtureCloneProfile(const char* tag);
void AiFixtureRemoveTree(const std::string& path);
void AiFixtureCopyTree(const std::string& src, const std::string& dst);

namespace {

constexpr TfEditCookie kTestCookie = 17;

const GUID kTestAiKeyGuid = {
    0x8f41b9c2, 0x5e17, 0x4c3a, {0x9d, 0x02, 0x6b, 0x44, 0x7e, 0x18, 0x2a, 0x90}};

struct Checker {
  int* checks = nullptr;
  int failures = 0;
  void Check(bool ok, const char* label) {
    if (checks) ++(*checks);
    if (!ok) {
      ++failures;
      std::printf("FAIL [%s]\n", label);
    }
  }
};

struct ScopeExit {
  std::function<void()> fn;
  ~ScopeExit() { if (fn) fn(); }
};

uint64_t NowMs() { return GetTickCount64(); }

std::string WideToUtf8Local(const std::wstring& w) {
  if (w.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string s(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n,
                      nullptr, nullptr);
  return s;
}

std::wstring Utf8Local(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                    nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

std::wstring WideEnv(const wchar_t* name) {
  wchar_t buf[MAX_PATH]{};
  const DWORD n = GetEnvironmentVariableW(name, buf, ARRAYSIZE(buf));
  return (n && n < ARRAYSIZE(buf)) ? std::wstring(buf, n) : std::wstring();
}

std::string ScratchDir(const char* tag) {
  char temp[MAX_PATH]{};
  GetTempPathA(MAX_PATH, temp);
  std::string dir = std::string(temp) + "autoime-ai26-" + tag + "-" +
                    std::to_string(GetCurrentProcessId());
  RemoveDirectoryA(dir.c_str());
  CreateDirectoryA(dir.c_str(), nullptr);
  return dir;
}

void RemoveDirRecursive(const std::string& path) {
  WIN32_FIND_DATAA fd{};
  HANDLE h = FindFirstFileA((path + "\\*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      const std::string name = fd.cFileName;
      if (name == "." || name == "..") continue;
      std::string child = path + "\\" + name;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        RemoveDirRecursive(child);
      else
        DeleteFileA(child.c_str());
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
  RemoveDirectoryA(path.c_str());
}

void WriteUtf8File(const std::string& path, const std::string& body) {
  HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(h, body.data(), static_cast<DWORD>(body.size()), &written, nullptr);
  CloseHandle(h);
}

bool FileExistsLocal(const std::string& path) {
  return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string FindAaidExe() {
  const std::string env = WideToUtf8Local(WideEnv(L"AUTOIME_AAID_EXE"));
  if (!env.empty() && FileExistsLocal(env)) return env;
  const std::string candidate = "D:\\autostack\\auto-ai\\target\\debug\\aaid.exe";
  return FileExistsLocal(candidate) ? candidate : std::string();
}

void PumpMessages() {
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
}

LRESULT CALLBACK TestHostWndProc(HWND wnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  return DefWindowProcW(wnd, msg, wparam, lparam);
}

HWND CreateForegroundHostWindow() {
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = &TestHostWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AutoImeAi26TestHost";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    registered = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }
  HWND hwnd = CreateWindowExW(0, L"AutoImeAi26TestHost", L"AI26 Test Host",
                              WS_OVERLAPPEDWINDOW, 80, 80, 520, 360,
                              nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!hwnd) return nullptr;
  ShowWindow(hwnd, SW_SHOW);
  const DWORD cur_tid = GetCurrentThreadId();
  for (int attempt = 0; attempt < 8; ++attempt) {
    if (GetForegroundWindow() == hwnd && GetFocus() == hwnd) break;
    const HWND fg = GetForegroundWindow();
    const DWORD fg_tid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const bool attach = fg_tid && fg_tid != cur_tid &&
                        AttachThreadInput(cur_tid, fg_tid, TRUE) != FALSE;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    SetActiveWindow(hwnd);
    SetFocus(hwnd);
    if (attach) AttachThreadInput(cur_tid, fg_tid, FALSE);
    SetFocus(hwnd);
    PumpMessages();
    Sleep(40);
  }
  std::printf("AI_HOST hwnd=%p fg=%p focus=%p last_err=%lu\n",
              static_cast<void*>(hwnd), static_cast<void*>(GetForegroundWindow()),
              static_cast<void*>(GetFocus()), GetLastError());
  return hwnd;
}

struct FakeDoc;
struct CompObj;
struct ScopeProp;

class RangeObj final : public ITfRange {
 public:
  RangeObj(FakeDoc* doc, LONG s, LONG e, CompObj* comp = nullptr);
  ~RangeObj();
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITfRange) *out = static_cast<ITfRange*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG r = --refs_;
    if (r == 0) delete this;
    return r;
  }

  STDMETHODIMP GetText(TfEditCookie ec, DWORD, WCHAR* buf, ULONG max, ULONG* copied) override;
  STDMETHODIMP SetText(TfEditCookie ec, DWORD, const WCHAR* text, LONG len) override;
  STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
  STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
  STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftStart(TfEditCookie, LONG count, LONG* moved, const TF_HALTCOND*) override {
    const LONG old = start_;
    start_ = (std::max)(0L, (std::min)(end_, start_ + count));
    if (moved) *moved = start_ - old;
    return S_OK;
  }
  STDMETHODIMP ShiftEnd(TfEditCookie, LONG count, LONG* moved, const TF_HALTCOND*) override {
    const LONG old = end_;
    end_ = (std::max)(start_, end_ + count);
    if (moved) *moved = end_ - old;
    return S_OK;
  }
  STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange* other, TfAnchor) override;
  STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange* other, TfAnchor) override;
  STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP IsEmpty(TfEditCookie, BOOL* empty) override {
    *empty = (start_ == end_) ? TRUE : FALSE;
    return S_OK;
  }
  STDMETHODIMP Collapse(TfEditCookie, TfAnchor anchor) override {
    if (anchor == TF_ANCHOR_START) end_ = start_; else start_ = end_;
    return S_OK;
  }
  STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP CompareStart(TfEditCookie, ITfRange* other, TfAnchor anchor, LONG* res) override;
  STDMETHODIMP CompareEnd(TfEditCookie, ITfRange* other, TfAnchor anchor, LONG* res) override {
    return CompareStart(0, other, anchor, res);
  }
  STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
  STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
  STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
  STDMETHODIMP Clone(ITfRange** out) override;
  STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }

 private:
  FakeDoc* doc_;
  LONG start_, end_;
  CompObj* comp_;
  ULONG refs_ = 1;
  friend struct FakeDoc;
  friend struct CompObj;
};

struct ScopeProp final : public ITfProperty, public ITfInputScope {
  explicit ScopeProp(InputScope k) : kind(k) {}
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITfProperty || id == IID_ITfReadOnlyProperty)
      *out = static_cast<ITfProperty*>(this);
    else if (id == IID_ITfInputScope)
      *out = static_cast<ITfInputScope*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override { return --refs_; }
  STDMETHODIMP GetType(GUID*) override { return E_NOTIMPL; }
  STDMETHODIMP EnumRanges(TfEditCookie, IEnumTfRanges**, ITfRange*) override { return E_NOTIMPL; }
  STDMETHODIMP GetValue(TfEditCookie, ITfRange*, VARIANT* value) override {
    VariantInit(value);
    value->vt = VT_UNKNOWN;
    value->punkVal = static_cast<ITfInputScope*>(this);
    AddRef();
    return S_OK;
  }
  STDMETHODIMP GetContext(ITfContext**) override { return E_NOTIMPL; }
  STDMETHODIMP GetPhrase(BSTR**, UINT*) override { return E_NOTIMPL; }
  STDMETHODIMP GetRegularExpression(BSTR*) override { return E_NOTIMPL; }
  STDMETHODIMP GetSRGS(BSTR*) override { return E_NOTIMPL; }
  STDMETHODIMP GetXML(BSTR*) override { return E_NOTIMPL; }
  STDMETHODIMP FindRange(TfEditCookie, ITfRange*, ITfRange**, TfAnchor) override { return E_NOTIMPL; }
  STDMETHODIMP SetValueStore(TfEditCookie, ITfRange*, ITfPropertyStore*) override { return E_NOTIMPL; }
  STDMETHODIMP SetValue(TfEditCookie, ITfRange*, const VARIANT*) override { return E_NOTIMPL; }
  STDMETHODIMP Clear(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
  STDMETHODIMP GetInputScopes(InputScope** scopes, UINT* count) override {
    *count = 1;
    *scopes = static_cast<InputScope*>(CoTaskMemAlloc(sizeof(InputScope)));
    if (!*scopes) return E_OUTOFMEMORY;
    (*scopes)[0] = kind;
    return S_OK;
  }
 private:
  InputScope kind;
  ULONG refs_ = 1;
};

struct FakeDoc final : public ITfContext, public ITfContextComposition,
                       public ITfInsertAtSelection {
  explicit FakeDoc(std::wstring initial = L"")
      : text(std::move(initial)), sel_start(0), sel_end(0) {}
  ~FakeDoc() {
    for (RangeObj* r : ranges) r->doc_ = nullptr;
    ranges.clear();
  }

  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITfContext)
      *out = static_cast<ITfContext*>(this);
    else if (id == IID_ITfContextComposition)
      *out = static_cast<ITfContextComposition*>(this);
    else if (id == IID_ITfInsertAtSelection)
      *out = static_cast<ITfInsertAtSelection*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override { return --refs_; }

  STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* edit, DWORD flags,
                                  HRESULT* result) override {
    if (reject_request) return E_ACCESSDENIED;
    if (async_edit && (flags & TF_ES_SYNC)) {
      *result = TF_E_SYNCHRONOUS;
      return S_OK;
    }
    if (flags & TF_ES_ASYNC) {
      if (async_session) async_session.Reset();
      async_session = edit;
      *result = TF_S_ASYNC;
      return S_OK;
    }
    *result = edit->DoEditSession(kTestCookie);
    return S_OK;
  }
  STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG count, TF_SELECTION* sel, ULONG* fetched) override {
    if (!count || !sel) return E_INVALIDARG;
    RangeObj* r = new RangeObj(this, sel_start, sel_end);
    sel[0].range = static_cast<ITfRange*>(r);
    sel[0].style.ase = TF_AE_END;
    sel[0].style.fInterimChar = FALSE;
    if (fetched) *fetched = 1;
    return S_OK;
  }
  STDMETHODIMP SetSelection(TfEditCookie ec, ULONG count, const TF_SELECTION* sel) override {
    if (ec != kTestCookie || count != 1 || !sel || !sel[0].range) return E_INVALIDARG;
    RangeObj* r = RangeFromItf(sel[0].range);
    if (!r) return E_FAIL;
    sel_start = r->start_;
    sel_end = r->end_;
    ++sel_sets;
    return S_OK;
  }
  STDMETHODIMP GetStart(TfEditCookie, ITfRange** out) override {
    *out = static_cast<ITfRange*>(new RangeObj(this, 0, 0));
    return S_OK;
  }
  STDMETHODIMP GetEnd(TfEditCookie, ITfRange** out) override {
    *out = static_cast<ITfRange*>(new RangeObj(this, (LONG)text.size(), (LONG)text.size()));
    return S_OK;
  }
  STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
  STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
  STDMETHODIMP GetStatus(TF_STATUS* st) override {
    if (!st) return E_INVALIDARG;
    *st = TF_STATUS{};
    st->dwStaticFlags = readonly ? TF_SD_READONLY : 0;
    st->dwDynamicFlags = readonly ? TF_SD_READONLY : 0;
    return S_OK;
  }
  STDMETHODIMP GetProperty(REFGUID id, ITfProperty** out) override {
    *out = nullptr;
    if (id != GUID_PROP_INPUTSCOPE || !has_scope || !scope_prop_) return E_FAIL;
    *out = scope_prop_;
    scope_prop_->AddRef();
    return S_OK;
  }
  STDMETHODIMP GetAppProperty(REFGUID id, ITfReadOnlyProperty** out) override {
    *out = nullptr;
    if (id != GUID_PROP_INPUTSCOPE || !has_scope || !scope_prop_) return S_FALSE;
    *out = static_cast<ITfReadOnlyProperty*>(scope_prop_);
    scope_prop_->AddRef();
    return S_OK;
  }
  STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
  STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
  STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
  STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }
  STDMETHODIMP InWriteSession(TfClientId, BOOL* in_write) override {
    if (in_write) *in_write = FALSE;
    return S_OK;
  }

  // ITfContextComposition
  STDMETHODIMP StartComposition(TfEditCookie ec, ITfRange* range,
                                ITfCompositionSink*, ITfComposition** out) override;
  STDMETHODIMP EnumCompositions(IEnumITfCompositionView**) override { return E_NOTIMPL; }
  STDMETHODIMP FindComposition(TfEditCookie, ITfRange*, IEnumITfCompositionView**) override { return E_NOTIMPL; }
  STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView*, ITfCompositionSink*, ITfComposition**) override { return E_NOTIMPL; }

  // ITfInsertAtSelection
  STDMETHODIMP InsertTextAtSelection(TfEditCookie ec, DWORD, const WCHAR* value,
                                     LONG len, ITfRange** out) override {
    if (ec != kTestCookie || readonly || reject_write) return E_ACCESSDENIED;
    ReplaceText(sel_start, sel_end, std::wstring(value, len), nullptr);
    const LONG pos = sel_start + len;
    sel_start = sel_end = pos;
    if (out) *out = static_cast<ITfRange*>(new RangeObj(this, pos, pos));
    return S_OK;
  }
  STDMETHODIMP InsertEmbeddedAtSelection(TfEditCookie, DWORD, IDataObject*, ITfRange**) override { return E_NOTIMPL; }

  void ReplaceText(LONG s, LONG e, const std::wstring& rep, RangeObj* target) {
    text.replace(static_cast<size_t>(s), static_cast<size_t>(e - s), rep);
    const LONG delta = static_cast<LONG>(rep.size()) - (e - s);
    for (RangeObj* r : ranges) {
      if (r == target) continue;
      if (r->start_ >= e) r->start_ += delta;
      else if (r->start_ > s) r->start_ = s;
      if (r->end_ >= e) r->end_ += delta;
      else if (r->end_ > s) r->end_ = s + static_cast<LONG>(rep.size());
    }
  }
  RangeObj* RangeFromItf(ITfRange* itf) const {
    const auto it = registry.find(itf);
    return it == registry.end() ? nullptr : it->second;
  }
  void RegisterRange(RangeObj* r, ITfRange* itf) { ranges.push_back(r); registry[itf] = r; }
  void UnregisterRange(RangeObj* r) {
    ranges.erase(std::remove(ranges.begin(), ranges.end(), r), ranges.end());
    for (auto it = registry.begin(); it != registry.end();) {
      if (it->second == r) it = registry.erase(it); else ++it;
    }
  }

  std::wstring text;
  LONG sel_start = 0;
  LONG sel_end = 0;
  int writes = 0;
  int set_text_calls = 0;
  int sel_sets = 0;
  bool readonly = false;
  bool reject_write = false;
  bool reject_request = false;
  bool async_edit = false;
  bool has_scope = false;
  InputScope scope_kind = IS_DEFAULT;
  std::vector<RangeObj*> ranges;
  std::map<ITfRange*, RangeObj*> registry;
  ULONG refs_ = 1;

  bool comp_active_ = false;
  int comp_end_count = 0;
  CompObj* comp_obj_ = nullptr;
  ScopeProp* scope_prop_ = nullptr;
  ComPtr<ITfEditSession> async_session;
};

struct CompObj final : public ITfComposition {
  CompObj(FakeDoc* doc, LONG s, LONG e) : doc_(doc), start_(s), end_(e) {}
  ~CompObj() {
    if (doc_ && doc_->comp_obj_ == this) {
      doc_->comp_obj_ = nullptr;
      doc_->comp_active_ = false;
    }
  }
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITfComposition) *out = static_cast<ITfComposition*>(this);
    if (!*out) return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
  STDMETHODIMP_(ULONG) Release() override {
    const ULONG r = --refs_;
    if (r == 0) delete this;
    return r;
  }
  STDMETHODIMP GetRange(ITfRange** out) override {
    if (!doc_) return E_FAIL;
    *out = static_cast<ITfRange*>(new RangeObj(doc_, start_, end_, this));
    return S_OK;
  }
  STDMETHODIMP ShiftStart(TfEditCookie, ITfRange* r) override;
  STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange* r) override;
  STDMETHODIMP EndComposition(TfEditCookie ec) override {
    if (!doc_ || ec != kTestCookie) return E_FAIL;
    ++doc_->comp_end_count;
    doc_->comp_active_ = false;
    return S_OK;
  }

  FakeDoc* doc_;
  LONG start_, end_;
  ULONG refs_ = 1;
};


STDMETHODIMP FakeDoc::StartComposition(TfEditCookie ec, ITfRange* range,
                                       ITfCompositionSink*, ITfComposition** out) {
  if (!range || !out || ec != kTestCookie) return E_INVALIDARG;
  RangeObj* r = RangeFromItf(range);
  if (!r) return E_FAIL;
  if (comp_obj_) return E_FAIL;
  comp_active_ = true;
  comp_obj_ = new CompObj(this, r->start_, r->end_);
  *out = static_cast<ITfComposition*>(comp_obj_);
  return S_OK;
}

RangeObj::RangeObj(FakeDoc* doc, LONG s, LONG e, CompObj* comp)
    : doc_(doc), start_(s), end_(e), comp_(comp) {
  doc_->RegisterRange(this, static_cast<ITfRange*>(this));
}
RangeObj::~RangeObj() {
  if (doc_) doc_->UnregisterRange(this);
}
STDMETHODIMP RangeObj::GetText(TfEditCookie, DWORD, WCHAR* buf, ULONG max, ULONG* copied) {
  if (!doc_) return E_FAIL;
  LONG n = (std::min)(end_ - start_, static_cast<LONG>(max));
  if (n < 0) n = 0;
  if (buf && n > 0) std::wmemcpy(buf, doc_->text.data() + start_, static_cast<size_t>(n));
  if (copied) *copied = static_cast<ULONG>(n);
  return S_OK;
}
STDMETHODIMP RangeObj::SetText(TfEditCookie cookie, DWORD, const WCHAR* text, LONG len) {
  if (!doc_ || cookie != kTestCookie || doc_->readonly || doc_->reject_write)
    return E_ACCESSDENIED;
  const std::wstring rep(text, len);
  doc_->ReplaceText(start_, end_, rep, this);
  end_ = start_ + static_cast<LONG>(len);
  if (comp_) comp_->end_ = end_;
  ++doc_->writes;
  ++doc_->set_text_calls;
  return S_OK;
}
STDMETHODIMP RangeObj::Clone(ITfRange** out) {
  if (!doc_ || !out) return E_FAIL;
  *out = static_cast<ITfRange*>(new RangeObj(doc_, start_, end_));
  return S_OK;
}
STDMETHODIMP RangeObj::CompareStart(TfEditCookie, ITfRange* other, TfAnchor anchor, LONG* res) {
  RangeObj* o = doc_ ? doc_->RangeFromItf(other) : nullptr;
  if (!o || !res) return E_FAIL;
  const LONG a = anchor == TF_ANCHOR_START ? start_ : end_;
  const LONG b = anchor == TF_ANCHOR_START ? o->start_ : o->end_;
  *res = a - b;
  return S_OK;
}
STDMETHODIMP RangeObj::ShiftStartToRange(TfEditCookie, ITfRange* other, TfAnchor) {
  RangeObj* o = doc_ ? doc_->RangeFromItf(other) : nullptr;
  if (!o) return E_FAIL;
  start_ = o->start_;
  return S_OK;
}
STDMETHODIMP RangeObj::ShiftEndToRange(TfEditCookie, ITfRange* other, TfAnchor) {
  RangeObj* o = doc_ ? doc_->RangeFromItf(other) : nullptr;
  if (!o) return E_FAIL;
  end_ = o->end_;
  return S_OK;
}

STDMETHODIMP CompObj::ShiftStart(TfEditCookie, ITfRange* r) {
  if (RangeObj* o = doc_->RangeFromItf(r)) start_ = o->start_;
  return S_OK;
}
STDMETHODIMP CompObj::ShiftEnd(TfEditCookie, ITfRange* r) {
  if (RangeObj* o = doc_->RangeFromItf(r)) end_ = o->end_;
  return S_OK;
}

struct DocMgrObj final : public ITfDocumentMgr {
  explicit DocMgrObj(FakeDoc* d) : doc(d) {}
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITfDocumentMgr) *out = static_cast<ITfDocumentMgr*>(this);
    if (!*out) return E_NOINTERFACE;
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return 1; }
  STDMETHODIMP_(ULONG) Release() override { return 1; }
  STDMETHODIMP CreateContext(TfClientId, DWORD, IUnknown*, ITfContext**, TfEditCookie*) override { return E_NOTIMPL; }
  STDMETHODIMP Push(ITfContext*) override { return E_NOTIMPL; }
  STDMETHODIMP Pop(DWORD) override { return E_NOTIMPL; }
  STDMETHODIMP GetTop(ITfContext** out) override {
    *out = static_cast<ITfContext*>(doc);
    doc->AddRef();
    return S_OK;
  }
  STDMETHODIMP GetBase(ITfContext** out) override { return GetTop(out); }
  STDMETHODIMP EnumContexts(IEnumTfContexts**) override { return E_NOTIMPL; }
 private:
  FakeDoc* doc;
};

struct ThreadMgrObj final : public ITfThreadMgr {
  explicit ThreadMgrObj(FakeDoc* d) : mgr(d) {}
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_IUnknown || id == IID_ITfThreadMgr) *out = static_cast<ITfThreadMgr*>(this);
    if (!*out) return E_NOINTERFACE;
    return S_OK;
  }
  STDMETHODIMP_(ULONG) AddRef() override { return 1; }
  STDMETHODIMP_(ULONG) Release() override { return 1; }
  STDMETHODIMP Activate(TfClientId* tid) override { *tid = 77; return S_OK; }
  STDMETHODIMP Deactivate() override { return S_OK; }
  STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr** out) override { *out = &mgr; return S_OK; }
  STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs**) override { return E_NOTIMPL; }
  STDMETHODIMP GetFocus(ITfDocumentMgr** out) override { *out = &mgr; return S_OK; }
  STDMETHODIMP SetFocus(ITfDocumentMgr*) override { return S_OK; }
  STDMETHODIMP AssociateFocus(HWND, ITfDocumentMgr*, ITfDocumentMgr**) override { return E_NOTIMPL; }
  STDMETHODIMP IsThreadFocus(BOOL* f) override { *f = TRUE; return S_OK; }
  STDMETHODIMP GetFunctionProvider(REFCLSID, ITfFunctionProvider**) override { return E_NOTIMPL; }
  STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders**) override { return E_NOTIMPL; }
  STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr**) override { return E_NOINTERFACE; }
 private:
  DocMgrObj mgr;
};

struct SettingsFileGuard {
  std::wstring previous;
  explicit SettingsFileGuard(const std::string& ini_path)
      : previous(WideEnv(L"AUTOIME_SETTINGS_FILE")) {
    const std::wstring wpath = Utf8Local(ini_path);
    SetEnvironmentVariableW(L"AUTOIME_SETTINGS_FILE", wpath.c_str());
  }
  ~SettingsFileGuard() {
    SetEnvironmentVariableW(L"AUTOIME_SETTINGS_FILE",
                            previous.empty() ? nullptr : previous.c_str());
  }
};

struct EnvVarGuard {
  std::wstring name, previous;
  bool had_previous = false;
  explicit EnvVarGuard(const wchar_t* n) : name(n) {
    const DWORD need = GetEnvironmentVariableW(n, nullptr, 0);
    if (need > 0) {
      std::wstring buf(need, L'\0');
      const DWORD got = GetEnvironmentVariableW(n, buf.data(), need);
      if (got > 0 && got < need) {
        buf.resize(got);
        previous = buf;
        had_previous = true;
      }
    }
  }
  ~EnvVarGuard() {
    SetEnvironmentVariableW(name.c_str(), had_previous ? previous.c_str() : nullptr);
  }
  void Set(const std::wstring& value) { SetEnvironmentVariableW(name.c_str(), value.c_str()); }
};

}  // namespace

struct AiTestAccess {
  struct SimFocusService final : public CTextService {
    static HWND& SimClassicHwnd() { static HWND h = nullptr; return h; }
    bool HasEditorForegroundFocus() override { return true; }
    HWND ClassicEditWindowForTarget() const override {
      if (SimClassicHwnd()) return SimClassicHwnd();
      HWND focus = GetFocus();
      if (!focus) return nullptr;
      wchar_t cls[32]{};
      if (!GetClassNameW(focus, cls, ARRAYSIZE(cls)) || _wcsicmp(cls, L"Edit") != 0)
        return nullptr;
      DWORD owner_pid = 0;
      const DWORD tid = GetWindowThreadProcessId(focus, &owner_pid);
      return (tid == GetCurrentThreadId() && owner_pid == GetCurrentProcessId()) ? focus : nullptr;
    }
  };
  static std::set<CTextService*>& SimSet() {
    static std::set<CTextService*> set;
    return set;
  }
  static CTextService* New(ITfThreadMgr* tm, bool focus_seam = false) {
    if (!g_hInst) g_hInst = GetModuleHandleW(nullptr);
    CTextService* s = focus_seam ? static_cast<CTextService*>(new SimFocusService())
                                : new CTextService();
    if (focus_seam) SimSet().insert(s);
    s->thread_mgr_ = tm;
    s->client_id_ = 77;
    s->generation_ = 1;
    s->router_.SetTarget(s);
    s->router_.OnFocus(s->generation_, true);
    return s;
  }
  static void Destroy(CTextService* s) {
    if (!s) return;
    s->ClosePanel();
    s->candidate_wnd_.Hide();
    if (s->composition_) {
      s->composition_->EndComposition(kTestCookie);
      s->composition_->Release();
      s->composition_ = nullptr;
    }
    if (s->active_ctx_) {
      s->active_ctx_->Release();
      s->active_ctx_ = nullptr;
    }
    s->engine_.Shutdown();
    s->rime_session_ = 0;
    s->router_.SetTarget(nullptr);
    if (SimSet().erase(s)) delete static_cast<SimFocusService*>(s);
    else s->Release();
  }
  static RimeEngine& Engine(CTextService* s) { return s->engine_; }
  static uintptr_t Session(CTextService* s) { return s->rime_session_; }
  static uintptr_t CreateSession(CTextService* s) {
    s->rime_session_ = s->engine_.CreateSession();
    return s->rime_session_;
  }
  static CandidateWindow& Win(CTextService* s) { return s->candidate_wnd_; }
  static autoime::AiPanel& Panel(CTextService* s) { return s->candidate_wnd_.ai(); }
  static ITfComposition* Composition(CTextService* s) { return s->composition_; }
  static ITfContext* ActiveContext(CTextService* s) { return s->active_ctx_; }
  static uintptr_t AiImeSession(CTextService* s) { return s->ai_ime_session_; }
  static uint64_t RequestId(CTextService* s) { return s->ai_request_id_; }
  static bool OpenAi(CTextService* s, ITfContext* ctx) { return s->OpenAi(ctx); }
  static bool OpenTsfPanel(CTextService* s, ITfContext* ctx, PanelKind kind) { return s->OpenPanel(ctx, kind); }
  static uint64_t Generation(CTextService* s) { return s->generation_; }
  static void ClearKeyGuard(CTextService* s) { s->emoji_confirm_vk_ = 0; }
  static HRESULT Restore(CTextService* s, ITfContext* ctx) { return s->RestoreComposition(ctx); }
  static void RunAction(CTextService* s, autoime::AiAction a) { s->RunAiAction(a); }
  static void Poll(CTextService* s) { s->PollAi(); }
  static void Accept(CTextService* s, bool explicit_insert) { s->AcceptAiResult(explicit_insert); }
  static bool AiKey(CTextService* s, ITfContext* ctx, const KeyEvent& k, bool apply) {
    return s->AiKey(ctx, k, apply);
  }
  static size_t AiPending(CTextService* s) { return s->ai_jobs_->PendingCount(); }
  static void CancelComposition(CTextService* s) { s->CancelComposition(); }
  static void SetCandidateVersion(CTextService* s, uint64_t v) { s->candidate_version_ = v; }
  static uint64_t CandidateVersion(CTextService* s) { return s->candidate_version_; }
  static void SetSettings(CTextService* s, const std::string& path) {
    s->settings_ = autoime::UserSettingsCache(path);
  }
  static void BindVoicePreviewTarget(CTextService* s, ITfContext* ctx, HWND owner,
                                     uint64_t cand_version, uint64_t generation) {
    if (s->emoji_context_) s->emoji_context_->Release();
    s->emoji_context_ = ctx;
    if (ctx) ctx->AddRef();
    s->emoji_owner_ = owner;
    s->emoji_candidate_version_ = cand_version;
    s->emoji_generation_ = generation;
  }
};

int TestAiRoutingFixture(int* checks) {
  Checker c{checks, 0};
  using namespace autoime;
  {
    EnvVarGuard outer(L"AAID_URL");
    outer.Set(L"http://127.0.0.1:54321");
    {
      EnvVarGuard inner(L"AAID_URL");
      inner.Set(L"http://127.0.0.1:12345");
      wchar_t mid[128]{}; GetEnvironmentVariableW(L"AAID_URL", mid, ARRAYSIZE(mid));
      c.Check(std::wstring(mid) == L"http://127.0.0.1:12345", "inner env guard value active");
    }
    wchar_t restored[128]{};
    GetEnvironmentVariableW(L"AAID_URL", restored, ARRAYSIZE(restored));
    c.Check(std::wstring(restored) == L"http://127.0.0.1:54321",
            "EnvVarGuard restores pre-existing AAID_URL value");
  }
  using namespace autoime::test;

  const std::string scratch = ScratchDir("routing");
  ScopeExit cleanup_scratch{[&] { RemoveDirRecursive(scratch); }};
  const std::string ini_path = scratch + "\\settings.ini";
  SettingsFileGuard settings_guard(ini_path);

  ControlledProvider local_p, remote_p, fake_aaid;
  c.Check(local_p.Start() && remote_p.Start() && fake_aaid.Start(),
          "controlled providers start");

  const uint16_t aaid_port = AllocateLoopbackPort();
  const std::string listen_addr = "127.0.0.1:" + std::to_string(aaid_port);
  const std::string cfg_path = scratch + "\\ai-daemon.at";
  const std::string cfg =
      "daemon {\n"
      "    listen_addr : \"" + listen_addr + "\"\n"
      "    default_provider : \"rem\"\n"
      "    default_model : \"m-remote\"\n"
      "    tier_routing {\n"
      "        min : [{ model : \"m-remote\", provider : \"rem\" }]\n"
      "    }\n"
      "    loc {\n"
      "        kind : \"openai\"\n"
      "        base_url : \"" + local_p.base_url() + "\"\n"
      "        auth_required : false\n"
      "        models : [{ id : \"m-local\", tier : \"min\" }]\n"
      "    }\n"
      "    rem {\n"
      "        kind : \"openai\"\n"
      "        base_url : \"" + remote_p.base_url() + "\"\n"
      "        api_key : \"dummy-controlled-key\"\n"
      "        models : [{ id : \"m-remote\", tier : \"min\" }]\n"
      "    }\n"
      "    locstr {\n"
      "        kind : \"openai\"\n"
      "        base_url : \"" + local_p.base_url() + "\"\n"
      "        auth_required : false\n"
      "        api_key : \"str-prov-secret\"\n"
      "        models : \"m-local, m-local-2\"\n"
      "    }\n"
      "    offsite {\n"
      "        kind : \"openai\"\n"
      "        base_url : \"https://offsite.invalid/v1\"\n"
      "        api_key : \"dummy-offsite-key\"\n"
      "        models : [{ id : \"m-offsite\", tier : \"min\" }]\n"
      "    }\n"
      "    odd {\n"
      "        kind : \"anthropic\"\n"
      "        base_url : \"" + local_p.base_url() + "\"\n"
      "        auth_required : false\n"
      "        models : [{ id : \"m-odd\", tier : \"min\" }]\n"
      "    }\n"
      "}\n";
  WriteUtf8File(cfg_path, cfg);

  AaidProcess aaid;
  const std::string aaid_exe = FindAaidExe();
  c.Check(!aaid_exe.empty(), "prebuilt aaid.exe exists");
  const auto launch = aaid.Start(aaid_exe, cfg_path, listen_addr, scratch + "\\aaid.log");
  c.Check(launch.ok, "real aaid becomes ready");
  std::printf("AI_AAID ready_ms=%llu base=%s\n",
              static_cast<unsigned long long>(launch.ready_ms), aaid.url().c_str());
  ScopeExit stop_aaid{[&] { aaid.Stop(); }};

  const std::string fake_models =
      "{\"models\":[{\"provider\":\"loc\",\"model\":\"m-local\"},"
      "{\"provider\":\"rem\",\"model\":\"m-remote\"}]}";
  fake_aaid.SetFakeAaid(true, fake_models);

  auto base_req = [&]() {
    AiRequest r;
    r.action = AiAction::kCorrect;
    r.location = AiLocation::kLocal;
    r.input_utf8 = "我觉的我们因该从新考虑";
    r.settings.ai_local_provider = "loc";
    r.settings.ai_local_model = "m-local";
    r.config_path_override = cfg_path;
    r.daemon_url_override = aaid.url();
    r.budget_ms = 4000;
    r.health_timeout_ms = 500;
    return r;
  };

  // 1. Default local positive through real aaid.
  local_p.SetResponse(200, "我觉得我们应该重新考虑");
  AiResponse ok = ExecuteAiRequest(base_req(), nullptr);
  c.Check(ok.status == AiResultStatus::kOk, "local positive status ok");
  c.Check(ok.text_utf8 == "我觉得我们应该重新考虑", "local positive text");
  c.Check(local_p.CountForPath("/v1/chat/completions") == 1, "local provider called once");
  c.Check(remote_p.CountForPath("/v1/chat/completions") == 0, "remote provider untouched");
  {
    const auto reqs = local_p.requests();
    if (!reqs.empty()) {
      const std::string body = reqs.back().body;
      c.Check(body.find("我觉的我们因该从新考虑") != std::string::npos,
              "upstream user text contains exact input");
      c.Check(body.find("m-local") != std::string::npos, "upstream model is local model");
      c.Check(body.find("dummy-controlled-key") == std::string::npos,
              "provider auth key never in payload body");
    }
    c.Check(ok.endpoint.find("127.0.0.1:" + std::to_string(local_p.port())) != std::string::npos,
            "response endpoint reports verified local endpoint");
  }

  // 1b. aaid-compatible comma-separated string models list + api_key present in block.
  {
    AiRequest r = base_req();
    r.settings.ai_local_provider = "locstr";
    r.settings.ai_local_model = "m-local";
    local_p.SetResponse(200, "字符串模型列表回复");
    const int loc_calls_before = local_p.CountForPath("/v1/chat/completions");
    const AiResponse rstr = ExecuteAiRequest(r, nullptr);
    const auto lreqs = local_p.requests();
    const bool secret_not_sent = lreqs.empty() ||
        lreqs.back().body.find("str-prov-secret") == std::string::npos;
    c.Check(rstr.status == AiResultStatus::kOk && rstr.text_utf8 == "字符串模型列表回复" &&
                rstr.endpoint.find("127.0.0.1:" + std::to_string(local_p.port())) != std::string::npos &&
                local_p.CountForPath("/v1/chat/completions") == loc_calls_before + 1 &&
                remote_p.CountForPath("/v1/chat/completions") == 0 && secret_not_sent,
            "comma-separated models string local route verified and isolated");
  }

  // 2. Local failure with remote fallback configured -> remote stays zero.
  local_p.SetResponse(503, "local outage");
  const int local_before = local_p.CountForPath("/v1/chat/completions");
  const AiResponse fail_local = ExecuteAiRequest(base_req(), nullptr);
  c.Check(fail_local.status == AiResultStatus::kHttpError && fail_local.text_utf8.empty(),
          "local 503 returns error without text");
  c.Check(local_p.CountForPath("/v1/chat/completions") > local_before,
          "local failure reached local provider");
  c.Check(remote_p.CountForPath("/v1/chat/completions") == 0,
          "local failure never falls back to remote provider");
  const int local_after_fail = local_p.CountForPath("/v1/chat/completions");
  local_p.SetResponse(200, "恢复正常");

  // 3. Non-loopback / unsupported-kind providers in local mode fail before chat.
  const int fake_chat_before = fake_aaid.CountForPath("/v1/chat/completions");
  for (const char* prov : {"offsite", "odd"}) {
    AiRequest r = base_req();
    r.settings.ai_local_provider = prov;
    r.settings.ai_local_model = (std::string(prov) == "offsite") ? "m-offsite" : "m-odd";
    const AiResponse r1 = ExecuteAiRequest(r, nullptr);
    c.Check(r1.status == AiResultStatus::kBoundaryUnverified,
            "nonlocal or non-openai local route unverified");
  }
  c.Check(local_p.CountForPath("/v1/chat/completions") == local_after_fail &&
              remote_p.CountForPath("/v1/chat/completions") == 0,
          "local boundary rejection sends zero extra provider chat");

  // Point request at fake_aaid to count aaid-level chat calls directly on boundary rejections.
  {
    AiRequest r = base_req();
    r.daemon_url_override = fake_aaid.url();
    r.settings.ai_local_provider = "offsite";
    r.settings.ai_local_model = "m-offsite";
    const AiResponse rr = ExecuteAiRequest(r, nullptr);
    c.Check(rr.status == AiResultStatus::kBoundaryUnverified &&
                fake_aaid.CountForPath("/v1/chat/completions") == 0 &&
                fake_aaid.CountForPath("/v1/models") == 0,
            "local boundary fails before even contacting aaid");
  }
  (void)fake_chat_before;

  // 4. Unknown provider/model, non-loopback aaid URL -> zero chat.
  {
    AiRequest r = base_req();
    r.daemon_url_override = fake_aaid.url();
    r.settings.ai_local_provider = "loc";
    r.settings.ai_local_model = "does-not-exist";
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kDenied,
            "unknown local model denied");
    r = base_req();
    r.daemon_url_override = "http://10.255.255.1:17654";
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kDenied &&
                fake_aaid.CountForPath("/v1/chat/completions") == 0,
            "non-loopback aaid url denied with zero chat");
    r.daemon_url_override = "http://user:pw@127.0.0.1:" + std::to_string(aaid_port);
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kDenied,
            "aaid url with userinfo denied");
  }

  // 5. Explicit remote only when enabled and explicitly configured/selected.
  {
    AiRequest r = base_req();
    r.location = AiLocation::kRemote;
    r.input_utf8 = "仅发这句被选择的文本";
    r.settings.ai_remote_provider = "rem";
    r.settings.ai_remote_model = "m-remote";
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kDenied &&
                remote_p.CountForPath("/v1/chat/completions") == 0,
            "remote disabled setting blocks remote request");

    r.settings.ai_remote_enabled = true;
    const AiResponse rr = ExecuteAiRequest(r, nullptr);
    c.Check(rr.status == AiResultStatus::kOk &&
                remote_p.CountForPath("/v1/chat/completions") == 1,
            "explicit remote enabled sends once to remote provider");
    c.Check(local_p.CountForPath("/v1/chat/completions") == local_after_fail,
            "explicit remote sends zero to local provider");
    const auto rreqs = remote_p.requests();
    c.Check(!rreqs.empty() && rreqs.back().body.find("仅发这句被选择的文本") != std::string::npos,
            "remote request carries selected text");
    c.Check(!rreqs.empty() && rreqs.back().body.find("m-local") == std::string::npos,
            "remote request carries no local model chain");

    r.settings.ai_remote_model = "missing-model";
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kDenied &&
                remote_p.CountForPath("/v1/chat/completions") == 1,
            "unknown remote model sends zero remote chat");
  }

  // 6. Non-plain-text / malformed responses rejected on fake aaid.
  {
    AiRequest r = base_req();
    r.daemon_url_override = fake_aaid.url();
    fake_aaid.SetRawResponse(200, "{\"content\":\"部分文本\",\"tool_calls\":[{\"id\":\"1\",\"name\":\"run\"}],\"model\":\"m-local\"}");
    AiResponse rr = ExecuteAiRequest(r, nullptr);
    c.Check(rr.status == AiResultStatus::kInvalidResponse && rr.text_utf8.empty(),
            "tool_calls response rejected");
    fake_aaid.SetRawResponse(200, "{\"content\":\"被接受\",\"tool_calls\":{\"name\":\"x\"}}");
    AiResponse rr_obj = ExecuteAiRequest(r, nullptr);
    c.Check(rr_obj.status == AiResultStatus::kInvalidResponse && rr_obj.text_utf8.empty(),
            "object tool_calls rejected");
    fake_aaid.SetRawResponse(200, "{\"content\":\"被接受\",\"tool_calls\":\"call_1\"}");
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kInvalidResponse,
            "string tool_calls rejected");
    fake_aaid.SetRawResponse(200, "{\"error\":{\"message\":\"bad\"},\"content\":\"部分\",\"tool_calls\":[],\"model\":\"m-local\"}");
    rr = ExecuteAiRequest(r, nullptr);
    c.Check(rr.status == AiResultStatus::kInvalidResponse && rr.text_utf8.empty(),
            "error with partial content rejected");
    fake_aaid.SetRawResponse(200, "{\"content\":\"   \",\"tool_calls\":[],\"model\":\"m-local\"}");
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kInvalidResponse,
            "whitespace-only content rejected");
    fake_aaid.SetRawResponse(200, "not-json-at-all");
    c.Check(ExecuteAiRequest(r, nullptr).status == AiResultStatus::kInvalidResponse,
            "malformed json rejected");
  }

  // 7. Cancellation observed at Cancelled state with zero content after provider processed.
  {
    fake_aaid.SetRawResponse(200, "");
    fake_aaid.SetResponse(200, "迟到结果不应出现");
    fake_aaid.SetDelayMs(700);
    AiRequest r = base_req();
    r.daemon_url_override = fake_aaid.url();
    r.budget_ms = 4000;
    AiJobCenter center;
    const int fake_chat_base = fake_aaid.CountForPath("/v1/chat/completions");
    const uint64_t id = center.Start(r);
    const uint64_t deadline = NowMs() + 1500;
    while (fake_aaid.CountForPath("/v1/chat/completions") == fake_chat_base && NowMs() < deadline)
      Sleep(15);
    c.Check(fake_aaid.CountForPath("/v1/chat/completions") == fake_chat_base + 1,
            "cancel test request reached provider before cancel");
    center.Cancel(id);
    AiResponse cr;
    const uint64_t poll_deadline = NowMs() + 3000;
    bool polled = false;
    while (NowMs() < poll_deadline) {
      if (center.Poll(id, &cr)) { polled = true; break; }
      Sleep(20);
    }
    c.Check(polled && cr.status == AiResultStatus::kCancelled && cr.text_utf8.empty(),
            "cancelled job reaches Cancelled state with empty text");
    fake_aaid.SetDelayMs(0);
  }

  // 8. Timeout budget enforced with empty text.
  {
    fake_aaid.SetResponse(200, "超时结果");
    fake_aaid.SetDelayMs(1200);
    AiRequest r = base_req();
    r.daemon_url_override = fake_aaid.url();
    r.budget_ms = 400;
    const uint64_t t0 = NowMs();
    const AiResponse tr = ExecuteAiRequest(r, nullptr);
    const uint64_t elapsed = NowMs() - t0;
    c.Check(tr.status == AiResultStatus::kTimeout && tr.text_utf8.empty(),
            "timeout status returned with no partial text");
    c.Check(elapsed < 1500, "timeout respects total deadline budget");
    fake_aaid.SetDelayMs(0);
  }

  // 9. Missing service returns Unavailable quickly.
  {
    AiRequest r = base_req();
    r.daemon_url_override = "http://127.0.0.1:" + std::to_string(AllocateLoopbackPort());
    r.budget_ms = 5000;
    AiJobCenter center;
    const uint64_t t_submit = NowMs();
    const uint64_t job_id = center.Start(r);
    const uint64_t submit_ms = NowMs() - t_submit;
    AiResponse ur;
    const uint64_t poll_end = NowMs() + 6500;
    bool got_u = false;
    while (NowMs() < poll_end) {
      if (center.Poll(job_id, &ur)) { got_u = true; break; }
      Sleep(20);
    }
    std::printf("AI_UNAVAILABLE submit_ms=%llu result_code=%s\n",
                static_cast<unsigned long long>(submit_ms), ur.code.c_str());
    c.Check(got_u && ur.status == AiResultStatus::kUnavailable && ur.text_utf8.empty() &&
                submit_ms < 200,
            "uninstalled service returns unavailable asynchronously without blocking");
  }

  // 10. Settings compatibility: missing field defaults off, roundtrip persists.
  {
    WriteUtf8File(ini_path, "version=1\ntraditional=0\nprogrammer_mode=1\ngeneration=3\n");
    UserSettings s;
    std::string err;
    c.Check(LoadUserSettings(ini_path, &s, &err) && !s.ai_remote_enabled &&
                s.ai_local_provider.empty() && s.ai_remote_provider.empty(),
            "legacy settings default ai_remote_enabled off");
    s.ai_remote_enabled = true;
    s.ai_local_provider = "loc";
    s.ai_local_model = "m-local";
    s.ai_remote_provider = "rem";
    s.ai_remote_model = "m-remote";
    c.Check(SaveUserSettings(ini_path, &s, &err), "save ai settings");
    UserSettings back;
    c.Check(LoadUserSettings(ini_path, &back, &err) && back.ai_remote_enabled &&
                SameSettingsValues(s, back), "ai settings roundtrip preserves values");
    WriteUtf8File(ini_path, "version=1\nai_remote_provider=bad value;\n");
    c.Check(LoadUserSettings(ini_path, &back, &err) && back.ai_remote_provider.empty(),
            "malformed provider value ignored to default");
    WriteUtf8File(ini_path, "version=99\nai_remote_enabled=1\n");
    c.Check(!LoadUserSettings(ini_path, &back, &err), "unknown settings version rejected");
    UserSettings defaults;
    c.Check(SaveUserSettings(ini_path, &defaults, &err), "reset default settings file");
  }

  // 11. Sensitive (password / PIN), readonly, stale selection targets never send.
  {
    HWND host = CreateForegroundHostWindow();
    c.Check(host != nullptr, "test host window created");
    ScopeExit close_host{[&] { if (host) DestroyWindow(host); }};

    FakeDoc doc(L"选中的秘密文本");
    doc.sel_start = 0;
    doc.sel_end = static_cast<LONG>(doc.text.size());
    ThreadMgrObj tm(&doc);



    ScopeProp pin_scope(IS_NUMERIC_PIN);
    ScopeProp pass_scope(IS_PASSWORD);
    for (int mode = 0; mode < 2; ++mode) {
      CTextService* service = AiTestAccess::New(&tm, true);
      doc.has_scope = true;
      ScopeProp& scope = mode == 0 ? pin_scope : pass_scope;
      doc.scope_prop_ = &scope;
      const int b_chat = local_p.CountForPath("/v1/chat/completions");
      c.Check(!AiTestAccess::OpenAi(service, static_cast<ITfContext*>(&doc)) &&
                  !service->candidate_wnd_.ai().visible() &&
                  local_p.CountForPath("/v1/chat/completions") == b_chat,
              mode == 0 ? "PIN scope refuses to open or send" : "password scope refuses to open or send");
      AiTestAccess::Destroy(service);
    }
    doc.has_scope = false;
    doc.scope_prop_ = nullptr;

    {
      CTextService* service = AiTestAccess::New(&tm, true);
      doc.readonly = true;
      c.Check(!AiTestAccess::OpenAi(service, static_cast<ITfContext*>(&doc)) &&
                  !service->candidate_wnd_.ai().visible(),
              "readonly target refuses to open");
      doc.readonly = false;
      AiTestAccess::Destroy(service);
    }

    {
      HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", L"pw-text",
                                  WS_CHILD | WS_VISIBLE | ES_PASSWORD | ES_LEFT,
                                  10, 30, 200, 24, host, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
      c.Check(edit != nullptr, "password edit created");
      SetFocus(edit);
      AiTestAccess::SimFocusService::SimClassicHwnd() = edit;
      ScopeExit clear_sim_edit{[] { AiTestAccess::SimFocusService::SimClassicHwnd() = nullptr; }};
      PumpMessages();
      FakeDoc doc2(L"");
      ThreadMgrObj tm2(&doc2);
      CTextService* service = AiTestAccess::New(&tm2, true);
      c.Check(!AiTestAccess::OpenAi(service, static_cast<ITfContext*>(&doc2)) &&
                  !service->candidate_wnd_.ai().visible(),
              "classic ES_PASSWORD target refuses AI panel");
      AiTestAccess::Destroy(service);
      SetFocus(host);
      DestroyWindow(edit);
      PumpMessages();
    }

    {
      doc.has_scope = false;
      doc.sel_start = 0;
      doc.sel_end = static_cast<LONG>(doc.text.size());
      CTextService* service = AiTestAccess::New(&tm, true);
      autoime::UserSettings s;
      std::string err;
      autoime::LoadUserSettings(ini_path, &s, &err);
      s.ai_local_provider = "loc";
      s.ai_local_model = "m-local";
      s.ai_daemon_url = fake_aaid.url();
      autoime::SaveUserSettings(ini_path, &s, &err);
      EnvVarGuard aaid_url_env(L"AAID_URL");
      aaid_url_env.Set(Utf8Local(fake_aaid.url()).c_str());
      EnvVarGuard aaid_cfg_env(L"AUTOIME_AAID_CONFIG");
      aaid_cfg_env.Set(Utf8Local(cfg_path).c_str());
      fake_aaid.SetResponse(200, "不应该发出");
      service->settings_ = autoime::UserSettingsCache(ini_path);

      c.Check(AiTestAccess::OpenAi(service, static_cast<ITfContext*>(&doc)) &&
                  service->candidate_wnd_.ai().source() == autoime::AiSource::kSelection,
              "valid selection opens AI panel");
      const int before = fake_aaid.CountForPath("/v1/chat/completions");
      doc.sel_start = 2;
      doc.sel_end = 2;
      service->RunAiAction(autoime::AiAction::kCorrect);
      c.Check(fake_aaid.CountForPath("/v1/chat/completions") == before &&
                  service->ai_request_id_ == 0,
              "changed selection refuses to send request");
      c.Check(doc.text == L"选中的秘密文本", "stale target original text untouched");
      AiTestAccess::Destroy(service);
    }
  }

  aaid.Stop();
  local_p.Stop();
  remote_p.Stop();
  fake_aaid.Stop();
  return c.failures;
}




namespace {

bool ClickRect(HWND wnd, const RECT& r) {
  if (!wnd || IsRectEmpty(&r)) return false;
  const int x = (r.left + r.right) / 2;
  const int y = (r.top + r.bottom) / 2;
  SendMessageW(wnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
  SendMessageW(wnd, WM_LBUTTONUP, 0, MAKELPARAM(x, y));
  return true;
}

bool WriteClipboardTextWide(const std::wstring& text) {
  if (!OpenClipboard(nullptr)) return false;
  EmptyClipboard();
  const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
  bool ok = false;
  if (mem) {
    void* p = GlobalLock(mem);
    if (p) { std::memcpy(p, text.c_str(), bytes); GlobalUnlock(mem); }
    if (p && SetClipboardData(CF_UNICODETEXT, mem)) ok = true;
    else GlobalFree(mem);
  }
  CloseClipboard();
  return ok;
}

std::wstring ReadClipboardTextWide() {
  std::wstring out;
  if (!OpenClipboard(nullptr)) return out;
  HANDLE h = GetClipboardData(CF_UNICODETEXT);
  if (h) {
    const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
    if (p) out.assign(p);
    GlobalUnlock(h);
  }
  CloseClipboard();
  return out;
}

std::wstring ReadEditText(HWND edit) {
  wchar_t buf[8192]{};
  const int n = GetWindowTextW(edit, buf, ARRAYSIZE(buf));
  return std::wstring(buf, (std::max)(0, n));
}

std::string JsonEscapeTest(const std::string& s) {
  std::string out;
  for (char ch : s) {
    if (ch == '"') out += "\\\"";
    else if (ch == '\\') out += "\\\\";
    else if (ch == '\n') out += "\\n";
    else out.push_back(ch);
  }
  return out;
}

bool MakeAaidConfigFile(const std::string& path, const std::string& aaid_listen,
                        const std::string& local_base, const std::string& remote_base) {
  const std::string body =
      "daemon {\n"
      "    listen_addr : \"" + aaid_listen + "\"\n"
      "    default_provider : \"rem\"\n"
      "    default_model : \"m-remote\"\n"
      "    loc {\n"
      "        kind : \"openai\"\n"
      "        base_url : \"" + local_base + "\"\n"
      "        auth_required : false\n"
      "        models : [{ id : \"m-local\", tier : \"min\" }]\n"
      "    }\n"
      "    rem {\n"
      "        kind : \"openai\"\n"
      "        base_url : \"" + remote_base + "\"\n"
      "        api_key : \"k\"\n"
      "        models : [{ id : \"m-remote\", tier : \"min\" }]\n"
      "    }\n"
      "}\n";
  WriteUtf8File(path, body);
  return FileExistsLocal(path);
}

bool SaveDefaultAiSettings(const std::string& ini_path, const std::string& daemon_url) {
  autoime::UserSettings s;
  std::string err;
  if (!autoime::LoadUserSettings(ini_path, &s, &err)) return false;
  s.ai_daemon_url = daemon_url;
  s.ai_local_provider = "loc";
  s.ai_local_model = "m-local";
  return autoime::SaveUserSettings(ini_path, &s, &err);
}

bool TypeAsciiThroughService(CTextService* s, ITfContext* ctx, const char* text) {
  for (const char* p = text; *p; ++p) {
    BOOL te = FALSE, de = FALSE;
    const WPARAM vk = static_cast<WPARAM>(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    s->OnTestKeyDown(ctx, vk, 0, &te);
    s->OnKeyDown(ctx, vk, 0, &de);
    if (!de) {
      std::printf("TYPE_FAIL char=%c idx=%zu te=%d\n",
                  *p, static_cast<size_t>(p - text), (int)te);
      return false;
    }
  }
  return true;
}

// Fake old v3 owner pipe server that answers HELLO without capabilities and
// records whether any further op frame is ever sent.
struct OldOwnerPipeProbe {
  std::wstring pipe_name;
  HANDLE pipe = INVALID_HANDLE_VALUE;
  std::thread thread;
  bool hello_seen = false;
  bool second_frame_seen = false;
  bool thread_done = false;

  bool Start(uint32_t pid) {
    pipe_name = L"\\\\.\\pipe\\autoime-ai26-old-" + std::to_wstring(pid) +
                L"-" + std::to_wstring(GetTickCount());
    pipe = CreateNamedPipeW(pipe_name.c_str(), PIPE_ACCESS_DUPLEX,
                            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
                            1, 65536, 65536, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return false;
    thread = std::thread([this] {
      const BOOL connected = ConnectNamedPipe(pipe, nullptr);
      const DWORD gle = GetLastError();
      if (!connected && gle != ERROR_PIPE_CONNECTED) { thread_done = true; return; }
      char buf[65536];
      DWORD n = 0;
      if (ReadFile(pipe, buf, sizeof(buf), &n, nullptr) && n >= sizeof(autoime::ipc::Header)) {
        autoime::ipc::Header hdr{};
        std::memcpy(&hdr, buf, sizeof(hdr));
        hello_seen = hdr.op == static_cast<uint16_t>(autoime::ipc::Op::kHello) &&
                     hdr.magic == autoime::ipc::kMagic;
      }
      // Reply without optional capabilities tail (like an older owner build).
      autoime::ipc::Writer reply;
      reply.I32(1);
      reply.Str("0.3.0-old-owner");
      reply.Str("old-resources");
      reply.Str("old-user-dir");
      autoime::ipc::Header out_hdr{};
      out_hdr.magic = autoime::ipc::kMagic;
      out_hdr.version = autoime::ipc::kProtocolVersion;
      out_hdr.op = static_cast<uint16_t>(autoime::ipc::Op::kHelloReply);
      out_hdr.payload_len = static_cast<uint32_t>(reply.data().size());
      std::string msg(reinterpret_cast<const char*>(&out_hdr), sizeof(out_hdr));
      msg += reply.data();
      DWORD written = 0;
      WriteFile(pipe, msg.data(), static_cast<DWORD>(msg.size()), &written, nullptr);
      // Poll for any further bytes for up to 400 ms while client closes pipe.
      const uint64_t end = NowMs() + 400;
      while (NowMs() < end) {
        DWORD avail = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) break;  // client closed
        if (avail > 0) {
          second_frame_seen = true;
          break;
        }
        Sleep(10);
      }
      thread_done = true;
    });
    return true;
  }

  void Finish() {
    if (thread.joinable()) thread.join();
    if (pipe != INVALID_HANDLE_VALUE) {
      CloseHandle(pipe);
      pipe = INVALID_HANDLE_VALUE;
    }
  }
  ~OldOwnerPipeProbe() { Finish(); }
};

}  // namespace

int TestAiActionsFixture(int* checks) {
  Checker c{checks, 0};
  using namespace autoime;
  using namespace autoime::test;

  // --- Pure layout geometry across narrow widths and 100%/200% DPI ---
  struct LayoutCase { UINT dpi; LONG w; LONG h; };
  for (const auto& lc : {LayoutCase{96, 360, 250}, LayoutCase{96, 250, 236},
                         LayoutCase{192, 720, 500}, LayoutCase{192, 500, 472}}) {
    const RECT body{0, 60, lc.w, 60 + lc.h};
    const AiPanelLayout l = ComputeAiPanelLayout(body, lc.dpi);
    for (int i = 0; i < 6; ++i) {
      const RECT& r = l.action[i];
      c.Check(r.right > r.left && r.bottom > r.top &&
                  r.left >= body.left && r.right <= body.right,
              "action button rect inside body");
      for (int j = 0; j < i; ++j) {
        const RECT& o = l.action[j];
        const bool disjoint = r.right <= o.left || o.right <= r.left ||
                              r.bottom <= o.top || o.bottom <= r.top;
        c.Check(disjoint, "action button rects disjoint");
      }
    }
    const RECT* cmd[4] = {&l.accept, &l.insert, &l.copy, &l.cancel};
    for (int i = 0; i < 4; ++i) {
      c.Check(cmd[i]->right > cmd[i]->left && cmd[i]->left >= body.left &&
                  cmd[i]->right <= body.right && cmd[i]->bottom <= body.bottom,
              "command button inside body");
      for (int j = 0; j < i; ++j) {
        const RECT& a = *cmd[i];
        const RECT& b = *cmd[j];
        c.Check(a.right <= b.left || b.right <= a.left, "command buttons disjoint");
      }
    }
    c.Check(l.location_button.left >= body.left && l.location_button.right <= body.right &&
                l.location_button.right > l.location_button.left,
            "location button inside narrow body");
    c.Check(l.result.top >= l.input.bottom, "result below input box");
  }

  // --- Old owner without capability: client refuses locally and sends no op ---
  {
    OldOwnerPipeProbe probe;
    c.Check(probe.Start(GetCurrentProcessId()), "old owner pipe created");
    EngineClient client;
    std::string err;
    const bool connected = client.Connect(&err, 1000, probe.pipe_name);
    c.Check(connected && client.Hello(&err), "client hello against old pipe");
    AiCandidateRead read;
    const bool answered = client.ReadAiCandidate(99, 12345, 0, L"完整候选", &read, &err);
    c.Check(answered && read.status == AiCandidateStatus::kUnsupported,
            "old owner read maps to kUnsupported without IPC failure");
    client.Close();
    probe.Finish();
    c.Check(probe.hello_seen && !probe.second_frame_seen,
            "no kReadAiCandidate frame ever sent to old owner");
  }

  // --- Services + shared owner + real aaid + controlled provider A ---
  const std::string scratch = ScratchDir("actions");
  ScopeExit cleanup_scratch{[&] { RemoveDirRecursive(scratch); }};
  const std::string profile = AiFixtureCloneProfile("aiact");
  ScopeExit cleanup_profile{[&] { AiFixtureRemoveTree(profile); }};
  const std::string ini_path = scratch + "\\settings.ini";
  const std::string cfg_path = scratch + "\\ai-daemon.at";

  ControlledProvider providerA;
  c.Check(providerA.Start(), "actions provider A started");
  const uint16_t aaid_port = AllocateLoopbackPort();
  const std::string listen_addr = "127.0.0.1:" + std::to_string(aaid_port);
  c.Check(MakeAaidConfigFile(cfg_path, listen_addr, providerA.base_url(), providerA.base_url()),
          "actions aaid config written");
  AaidProcess aaid;
  const std::string aaid_exe = FindAaidExe();
  const auto launch = aaid.Start(aaid_exe, cfg_path, listen_addr, scratch + "\\aaid.log");
  c.Check(launch.ok, "actions real aaid started");
  std::printf("AI_ACTIONS_AAID ready_ms=%llu\n",
              static_cast<unsigned long long>(launch.ready_ms));

  SettingsFileGuard settings_guard(ini_path);
  autoime::UserSettings init_s;
  init_s.ai_local_provider = "loc";
  init_s.ai_local_model = "m-local";
  init_s.ai_daemon_url = aaid.url();
  std::string serr;
  c.Check(autoime::SaveUserSettings(ini_path, &init_s, &serr), "actions settings saved");
  EnvVarGuard aaid_cfg_env(L"AUTOIME_AAID_CONFIG");
  aaid_cfg_env.Set(Utf8Local(cfg_path).c_str());

  HWND host = CreateForegroundHostWindow();
  c.Check(host != nullptr && GetForegroundWindow() == host && GetFocus() == host,
          "actions foreground host ready");
  ScopeExit close_host{[&] { if (host) DestroyWindow(host); PumpMessages(); }};

  FakeDoc doc(L"");
  ThreadMgrObj tm(&doc);
  CTextService* raw = AiTestAccess::New(&tm, true);
  ScopeExit cleanup_service{[&] { AiTestAccess::Destroy(raw); }};

  RimeEngine& engine = AiTestAccess::Engine(raw);
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  engine.SetRemoteInstance("aiact-" + std::to_string(GetCurrentProcessId()));
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  std::string engine_err;
  const bool engine_ready = engine.EnsureReady(&engine_err);
  if (!engine_ready) std::printf("FAIL engine_ready err=%s\n", engine_err.c_str());
  c.Check(engine_ready, "shared owner ready for actions");
  c.Check(AiTestAccess::CreateSession(raw) != 0, "shared owner session created");
  const uintptr_t session = AiTestAccess::Session(raw);

  auto& win = AiTestAccess::Win(raw);
  auto& panel = AiTestAccess::Panel(raw);
  bool ai_toolbar_clicked = false;
  win.SetAiHandler([&](uint64_t v) {
    if (v == AiTestAccess::CandidateVersion(raw)) {
      ai_toolbar_clicked = true;
      AiTestAccess::OpenAi(raw, static_cast<ITfContext*>(&doc));
    }
  });

  auto poll_until = [&](int timeout_ms) {
    const uint64_t deadline = NowMs() + timeout_ms;
    while (NowMs() < deadline) {
      AiTestAccess::Poll(raw);
      if (panel.state() == autoime::AiPanel::State::Preview ||
          panel.state() == autoime::AiPanel::State::Error)
        return panel.state() == autoime::AiPanel::State::Preview;
      PumpMessages();
      Sleep(15);
    }
    return false;
  };
  auto press = [&](WPARAM vk) {
    BOOL te = FALSE, de = FALSE;
    raw->OnTestKeyDown(static_cast<ITfContext*>(&doc), vk, 0, &te);
    raw->OnKeyDown(static_cast<ITfContext*>(&doc), vk, 0, &de);
    return te == TRUE && de == TRUE;
  };

  // V-01: ls-disable-option in default-off shared owner state.
  const std::string ls_keys = "yonghukeyizaishezhiliguanbizhegexuanxiang";
  c.Check(TypeAsciiThroughService(raw, static_cast<ITfContext*>(&doc), ls_keys.c_str()),
          "typed ls-disable-option pinyin through TSF key sink");
  RimeEngine::Snapshot ls_snap;
  c.Check(engine.GetContext(session, &ls_snap) && !ls_snap.candidates.empty() &&
              ls_snap.is_composing,
          "ls-disable-option candidate page visible");
  const uint64_t version_before = ls_snap.version;
  const int page_before = ls_snap.page_no;
  const int hl_before = ls_snap.highlighted;
  const std::wstring preedit_before = ls_snap.preedit_utf16;
  const std::wstring doc_text_before = doc.text;
  c.Check(win.visible(), "candidate window visible before F4");

  if (hl_before < 0 || static_cast<size_t>(hl_before) >= ls_snap.candidates.size()) return c.failures;
  AiCandidateRead read1, read2;
  c.Check(engine.ReadCompleteCandidate(session, version_before, hl_before,
                                       ls_snap.candidates[hl_before], &read1) &&
              read1.status == AiCandidateStatus::kComplete,
          "shared owner verifies highlighted candidate complete");
  c.Check(read1.text == ls_snap.candidates[hl_before],
          "read-only text equals current highlighted candidate");
  c.Check(engine.ReadCompleteCandidate(session, version_before, hl_before,
                                       ls_snap.candidates[hl_before], &read2) &&
              read2.learned_count == read1.learned_count,
          "repeated read returns same learning count");
  RimeEngine::Snapshot after_read;
  c.Check(engine.GetContext(session, &after_read) &&
              after_read.version == version_before &&
              after_read.page_no == page_before &&
              after_read.highlighted == hl_before &&
              after_read.preedit_utf16 == preedit_before,
          "read-only query preserves version, page, highlight and preedit");
  std::printf("AI_LS_DISABLE default_off_candidate=%s covers_complete=1\n",
              WideToUtf8Local(read1.text).c_str());

  // Open via F4 candidate key (no model request on open).
  const int a_chat_open = providerA.CountForPath("/v1/chat/completions");
  BOOL te_f4 = FALSE, de_f4 = FALSE;
  raw->OnTestKeyDown(static_cast<ITfContext*>(&doc), VK_F4, 0, &te_f4);
  raw->OnKeyDown(static_cast<ITfContext*>(&doc), VK_F4, 0, &de_f4);
  c.Check(te_f4 && de_f4 && panel.visible() &&
              panel.source() == autoime::AiSource::kCandidate &&
              panel.input() == read1.text &&
              providerA.CountForPath("/v1/chat/completions") == a_chat_open,
          "F4 opens candidate panel with original text and zero requests");
  c.Check(GetFocus() == host, "F4 non-activating keeps editor focus");
  if (win.hwnd())
    c.Check((GetWindowLongPtrW(win.hwnd(), GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0,
            "candidate popup has WS_EX_NOACTIVATE");

  // Bare F4 inside open panel is non-recursive and sends nothing.
  c.Check(press(VK_F4) && AiTestAccess::Panel(raw).input() == read1.text &&
              providerA.CountForPath("/v1/chat/completions") == a_chat_open,
          "repeated F4 inside assistant has no recursion or request");

  // Toolbar AI button exists and opens candidate assistant via its handler.
  c.Check(!IsRectEmpty(&win.layout().ai_button), "toolbar AI button rect allocated");
  const int chat_before_toolbar = providerA.CountForPath("/v1/chat/completions");
  // Close candidate panel view opened by F4 first to click toolbar on candidate page.
  press(VK_ESCAPE);
  c.Check(win.visible() && !panel.visible(), "candidate page restored before toolbar click");
  ClickRect(win.hwnd(), win.layout().ai_button);
  c.Check(ai_toolbar_clicked && panel.visible() &&
              panel.source() == autoime::AiSource::kCandidate &&
              providerA.CountForPath("/v1/chat/completions") == chat_before_toolbar,
          "toolbar AI button opens candidate assistant without sending");
  press(VK_ESCAPE);

  // Reopen candidate F4 then Esc restores candidate window and exact page/highlight/preedit.
  c.Check(press(VK_F4) && panel.visible(), "F4 reopens candidate assistant before Esc");
  c.Check(press(VK_ESCAPE) && !panel.visible() && win.visible(), "Esc restores candidate window");
  RimeEngine::Snapshot after_esc;
  c.Check(engine.GetContext(session, &after_esc) &&
              after_esc.page_no == page_before &&
              after_esc.highlighted == hl_before &&
              after_esc.preedit_utf16 == preedit_before,
          "Esc preserves page number, highlight and preedit");
  AiCandidateRead after_esc_learn;
  bool esc_learn_ok = false;
  if (!after_esc.candidates.empty() && after_esc.highlighted >= 0 &&
      static_cast<size_t>(after_esc.highlighted) < after_esc.candidates.size() &&
      engine.ReadCompleteCandidate(session, after_esc.version, after_esc.highlighted,
                                   after_esc.candidates[after_esc.highlighted],
                                   &after_esc_learn)) {
    esc_learn_ok = after_esc_learn.learned_count == read1.learned_count;
  }
  c.Check(esc_learn_ok, "open and Esc do not learn original candidate");
  c.Check(doc.text == doc_text_before &&
              providerA.CountForPath("/v1/chat/completions") == a_chat_open,
          "open and Esc leave document text and provider calls unchanged");

  // Grammar-enabled state of ls-disable-option (optional model not bundled).
  const std::wstring gram_env = WideEnv(L"AUTOIME_GRAMMAR_MODEL");
  std::printf("AI_GRAMMAR_ENABLED status=NOT_RUN reason=%s\n",
              gram_env.empty() ? "grammar_model_not_present_on_machine"
                               : "env_model_alone_does_not_verify_enabled_state");

  // Non-segment partial coverage highlighted candidate returns kIncomplete.
  // Black-box via remote ReadCompleteCandidate: a 1-Han candidate on a 2-syllable
  // input ("zhongguo") cannot cover both syllables.
  {
    AiTestAccess::CancelComposition(raw);
    engine.ClearComposition(session);
    doc.sel_start = doc.sel_end = 0;
    doc.text.clear();
    TypeAsciiThroughService(raw, static_cast<ITfContext*>(&doc), "zhongguo");
    int partial_idx = -1, target_page = -1;
    std::wstring target_cand;
    RimeEngine::Snapshot cur;
    for (int p = 0; p < 5 && partial_idx < 0; ++p) {
      if (!engine.GetContext(session, &cur)) break;
      for (int idx = 0; idx < static_cast<int>(cur.candidates.size()); ++idx) {
        if (cur.candidates[idx].size() == 1) {
          partial_idx = idx;
          target_page = cur.page_no;
          target_cand = cur.candidates[idx];
          break;
        }
      }
      if (partial_idx < 0) engine.ProcessKey(session, 0xff56, 0);
    }
    bool incomplete_ok = false;
    int diag_status = -1;
    if (partial_idx >= 0) {
      for (int step = 0; step < 32; ++step) {
        if (!engine.GetContext(session, &cur)) break;
        if (cur.page_no == target_page && cur.highlighted == partial_idx) break;
        engine.ProcessKey(session, 0xff54, 0);
      }
      if (engine.GetContext(session, &cur) && cur.page_no == target_page &&
          cur.highlighted == partial_idx && !cur.segment_local &&
          cur.candidates[partial_idx] == target_cand) {
        AiCandidateRead pr;
        incomplete_ok = engine.ReadCompleteCandidate(
                            session, cur.version, cur.highlighted,
                            target_cand, &pr) &&
                        pr.status == AiCandidateStatus::kIncomplete &&
                        pr.text == target_cand;
        diag_status = static_cast<int>(pr.status);
      }
    }
    std::printf("AI_PARTIAL_COVERAGE page=%d idx=%d status=%d\n",
                target_page, partial_idx, diag_status);
    c.Check(partial_idx >= 0 && incomplete_ok,
            "non-segment partial coverage highlighted candidate returns kIncomplete");
  }

  // F2 segment local must not send highlighted partial candidate.
  AiTestAccess::CancelComposition(raw);
  engine.ClearComposition(session);
  doc.sel_start = doc.sel_end = 0;
  doc.text.clear();
  c.Check(TypeAsciiThroughService(raw, static_cast<ITfContext*>(&doc), "shide"),
          "typed shide for segment test");
  c.Check(press(VK_F2), "F2 toggles local segment via production key sink");
  RimeEngine::Snapshot seg_snap;
  c.Check(engine.GetContext(session, &seg_snap) && seg_snap.segment_local,
          "segment_local state active before F4");
  AiTestAccess::SetCandidateVersion(raw, seg_snap.version);
  AiCandidateRead seg_read;
  const bool seg_idx_ok = seg_snap.highlighted >= 0 &&
      static_cast<size_t>(seg_snap.highlighted) < seg_snap.candidates.size();
  c.Check(seg_idx_ok && engine.ReadCompleteCandidate(session, seg_snap.version, seg_snap.highlighted,
                                       seg_idx_ok ? seg_snap.candidates[seg_snap.highlighted] : L"",
                                       &seg_read) &&
              seg_read.status != AiCandidateStatus::kComplete,
          "segment-local highlighted candidate is not complete");
  const int chat_before_seg_f4 = providerA.CountForPath("/v1/chat/completions");
  c.Check(press(VK_F4) && !panel.visible(),
          "F4 on F2 segment refuses candidate source");
  RimeEngine::Snapshot after_seg_f4;
  c.Check(engine.GetContext(session, &after_seg_f4) && after_seg_f4.segment_local &&
              after_seg_f4.page_no == seg_snap.page_no &&
              after_seg_f4.highlighted == seg_snap.highlighted &&
              providerA.CountForPath("/v1/chat/completions") == chat_before_seg_f4,
          "refused segment candidate keeps composition and sends zero requests");

  // Stale version and candidate identity mismatch rejected at owner.
  AiTestAccess::CancelComposition(raw);
  engine.ClearComposition(session);
  doc.text.clear();
  doc.sel_start = doc.sel_end = 0;
  TypeAsciiThroughService(raw, static_cast<ITfContext*>(&doc), "nihao");
  RimeEngine::Snapshot v1;
  engine.GetContext(session, &v1);
  c.Check(engine.ProcessKey(session, 0xff54, 0), "Down arrow moves highlight without selecting");
  RimeEngine::Snapshot v2;
  engine.GetContext(session, &v2);
  AiCandidateRead stale_read;
  const bool stale_idx_ok = v1.highlighted >= 0 && static_cast<size_t>(v1.highlighted) < v1.candidates.size();
  const bool stale2_idx_ok = v2.highlighted >= 0 && static_cast<size_t>(v2.highlighted) < v2.candidates.size();
  c.Check(stale_idx_ok && v2.version != v1.version &&
              engine.ReadCompleteCandidate(session, v1.version, v1.highlighted,
                                           stale_idx_ok ? v1.candidates[v1.highlighted] : L"", &stale_read) &&
              stale_read.status == AiCandidateStatus::kStale,
          "pre-page/highlight old version is rejected as stale");
  AiCandidateRead wrong_identity;
  c.Check(engine.ReadCompleteCandidate(session, v2.version, v2.highlighted,
                                       (stale2_idx_ok ? v2.candidates[v2.highlighted] : L"") + L"错字",
                                       &wrong_identity) &&
              wrong_identity.status == AiCandidateStatus::kStale,
          "mismatched candidate identity text is rejected");

  // Synthetic wrong sentence and AutoLang/1.2.3/path sentence across all six actions.
  AiTestAccess::CancelComposition(raw);
  engine.ClearComposition(session);
  const std::wstring prefix_doc = L"前文标记不可发送";
  const std::wstring suffix_doc = L"后文标记不可发送";
  const wchar_t* inputs[2] = {L"我觉的我们因该从新考虑",
                              L"AutoLang 版本 1.2.3 路径 D:\\work\\core"};
  const wchar_t* replies[2][6] = {
      {L"我觉得我们应该重新考虑", L"我觉得应重新考虑", L"我觉得我们应当重新考虑",
       L"I think we should reconsider", L"我觉的我们因该从新考虑，并尽快复盘原因",
       L"这句话的意思是：我们应该重新思考该方案。"},
      {L"AutoLang 版本 1.2.3 路径 D:\\work\\core", L"AutoLang 1.2.3，路径 D:\\work\\core",
       L"AutoLang（版本 1.2.3）位于路径 D:\\work\\core", L"AutoLang 1.2.3 path D:\\work\\core",
       L"AutoLang 版本 1.2.3 路径 D:\\work\\core，可直接编译。", L"AutoLang 是一个技术项目，版本 1.2.3 的路径如上。"},
  };
  const wchar_t* action_prompt_keywords[6] = {
      L"纠错器", L"精简助手", L"润色助手", L"翻译助手", L"续写助手", L"用户问题"};

  for (int s_idx = 0; s_idx < 2; ++s_idx) {
    doc.text = prefix_doc + inputs[s_idx] + suffix_doc;
    doc.sel_start = static_cast<LONG>(prefix_doc.size());
    doc.sel_end = static_cast<LONG>(prefix_doc.size() + wcslen(inputs[s_idx]));
    for (int a = 0; a < 6; ++a) {
      raw->ClosePanel(true);
      SetFocus(host);
      PumpMessages();
      providerA.SetResponse(200, WideToUtf8Local(replies[s_idx][a]));
      const int before_open_count = providerA.CountForPath("/v1/chat/completions");
      BOOL pe = FALSE;
      raw->OnPreservedKey(static_cast<ITfContext*>(&doc), kTestAiKeyGuid, &pe);
      c.Check(pe && panel.visible() &&
                  panel.source() == autoime::AiSource::kSelection &&
                  panel.input() == inputs[s_idx] &&
                  providerA.CountForPath("/v1/chat/completions") == before_open_count,
              "selection opens via Ctrl+Shift+F4 preserved key without sending");
      if (s_idx == 0 && a == 0) {
        // Probe / repeated Test / key repeat cannot trigger model requests.
        BOOL e1 = FALSE, e2 = FALSE, er = FALSE;
        raw->OnTestKeyDown(static_cast<ITfContext*>(&doc), '1', 0, &e1);
        raw->OnTestKeyDown(static_cast<ITfContext*>(&doc), '1', 0, &e2);
        raw->OnKeyDown(static_cast<ITfContext*>(&doc), '1', (1L << 30), &er);
        c.Check(e1 && e2 && er && AiTestAccess::RequestId(raw) == 0 &&
                    providerA.CountForPath("/v1/chat/completions") == before_open_count,
                "Test probes and key repeat produce zero requests");
      }
      if (a % 2 == 0) {
        // Mouse click on the exact button rect -> same action.
        const RECT r = panel.layout().action[a];
        ClickRect(win.hwnd(), r);
      } else {
        press(static_cast<WPARAM>('1' + a));
      }
      const bool preview_ok = poll_until(3000);
      c.Check(preview_ok && panel.result() == replies[s_idx][a],
              "action result preview matches controlled provider reply");
      const auto logs = providerA.requests();
      if (!logs.empty()) {
        const std::string last_body = logs.back().body;
        c.Check(last_body.find(JsonEscapeTest(WideToUtf8Local(inputs[s_idx]))) != std::string::npos,
                "provider received exact selected sentence");
        c.Check(last_body.find(WideToUtf8Local(prefix_doc)) == std::string::npos &&
                    last_body.find(WideToUtf8Local(suffix_doc)) == std::string::npos,
                "surrounding unselected document never sent");
        if (a < 6)
          c.Check(last_body.find(WideToUtf8Local(action_prompt_keywords[a])) != std::string::npos,
                  "action instruction prompt matches selected action");
      }
      raw->ClosePanel(true);
    }
  }
  std::printf("AI_ACTIONS six_action_matrix done chat_requests=%d\n",
              providerA.CountForPath("/v1/chat/completions"));

  // Keyboard and mouse trigger the exact same action and request bytes.
  {
    doc.text = L"一致性问题";
    doc.sel_start = 0;
    doc.sel_end = static_cast<LONG>(doc.text.size());
    providerA.SetResponse(200, "统一动作结果");
    raw->ClosePanel(true);
    SetFocus(host);
    BOOL pe = FALSE;
    raw->OnPreservedKey(static_cast<ITfContext*>(&doc), kTestAiKeyGuid, &pe);
    press('3');  // 润色 via keyboard
    const bool kb_ok = poll_until(3000);
    const std::wstring kb_result = panel.result();
    std::string kb_body;
    const auto klogs = providerA.requests();
    if (!klogs.empty()) kb_body = klogs.back().body;
    raw->ClosePanel(true);
    SetFocus(host);
    raw->OnPreservedKey(static_cast<ITfContext*>(&doc), kTestAiKeyGuid, &pe);
    ClickRect(win.hwnd(), panel.layout().action[2]);  // same action via mouse
    const bool ms_ok = poll_until(3000);
    std::string ms_body;
    const auto mlogs = providerA.requests();
    if (!mlogs.empty()) ms_body = mlogs.back().body;
    c.Check(kb_ok && ms_ok && kb_result == L"统一动作结果" &&
                panel.result() == kb_result && kb_body == ms_body && !kb_body.empty(),
            "keyboard and mouse produce identical action, reply and request body");

    KeyEvent ctrl_l{};
    ctrl_l.vk = 'L';
    ctrl_l.mods.ctrl = true;
    c.Check(panel.location() == AiLocation::kLocal &&
                panel.HandleKey(ctrl_l, true) &&
                panel.location() == AiLocation::kLocal,
            "Ctrl+L with remote disabled stays on local");
    autoime::UserSettings s_on;
    std::string serr_on;
    autoime::LoadUserSettings(ini_path, &s_on, &serr_on);
    s_on.ai_remote_enabled = true;
    autoime::SaveUserSettings(ini_path, &s_on, &serr_on);
    AiTestAccess::SetSettings(raw, ini_path);
    panel.HandleKey(ctrl_l, true);
    c.Check(panel.location() == AiLocation::kRemote &&
                panel.location_text().find(L"远程") != std::wstring::npos,
            "Ctrl+L after explicit permission switches to remote label");
    panel.HandleKey(ctrl_l, true);
    c.Check(panel.location() == AiLocation::kLocal, "Ctrl+L switches back to local");
    s_on.ai_remote_enabled = false;
    autoime::SaveUserSettings(ini_path, &s_on, &serr_on);
    raw->ClosePanel(true);
  }

  // Blank question panel: independent Chinese pinyin session, no editor prewrite,
  // no recursive assistant, Ask default read-only copies on Enter.
  {
    doc.text = L"原稿正文保持";
    doc.sel_start = doc.sel_end = 4;
    doc.sel_start = doc.sel_end = 4;
    doc.writes = 0;
    raw->ClosePanel(true);
    SetFocus(host);
    BOOL pe = FALSE;
    raw->OnPreservedKey(static_cast<ITfContext*>(&doc), kTestAiKeyGuid, &pe);
    const uintptr_t q_session = AiTestAccess::AiImeSession(raw);
    c.Check(pe && panel.visible() && panel.source() == autoime::AiSource::kQuestion &&
                panel.focus_input() && q_session != 0 && q_session != session,
            "blank Ctrl+Shift+F4 opens question with independent pinyin session");
    const int chat_before_q = providerA.CountForPath("/v1/chat/completions");
    const int writes_before_q = doc.writes;
    c.Check(TypeAsciiThroughService(raw, static_cast<ITfContext*>(&doc), "nihao") &&
                press(VK_SPACE),
            "question pinyin keys consumed inside assistant");
    c.Check(panel.input().find(L"你好") != std::wstring::npos &&
                doc.text == L"原稿正文保持" && doc.writes == writes_before_q,
            "Chinese question goes to panel input without editor prewrite");
    RimeEngine::Snapshot main_ctx;
    c.Check(!engine.GetContext(session, &main_ctx) || main_ctx.preedit_utf16.empty(),
            "question typing does not occupy main pinyin session");
    c.Check(press(VK_F4) && AiTestAccess::AiImeSession(raw) == q_session &&
                providerA.CountForPath("/v1/chat/completions") == chat_before_q &&
                panel.input().find(L"你好") != std::wstring::npos,
            "F4 inside question input is non-recursive and sends zero requests");

    providerA.SetResponse(200, "这是纯文本回答");
    c.Check(press(VK_RETURN), "Enter in question input runs Ask action");
    const bool q_preview = poll_until(3000);
    c.Check(q_preview && panel.result() == L"这是纯文本回答",
            "Ask answer previewed as plain text");
    const int writes_before_accept = doc.writes;
    c.Check(press(VK_RETURN), "second Enter accepts Ask by copying");
    Sleep(50);
    c.Check(!panel.visible() && ReadClipboardTextWide() == L"这是纯文本回答" &&
                doc.text == L"原稿正文保持" && doc.writes == writes_before_accept &&
                providerA.CountForPath("/v1/chat/completions") > chat_before_q,
            "Ask default confirm copies to clipboard with zero editor writes");
  }

  // Voice preview source: action result returns to voice preview without editor
  // write, and original transcript stays recoverable via F2 in voice preview.
  {
    doc.text = L"语音正文保持";
    doc.sel_start = doc.sel_end = 4;
    raw->ClosePanel(true);
    SetFocus(host);
    c.Check(AiTestAccess::OpenTsfPanel(raw, static_cast<ITfContext*>(&doc), PanelKind::Voice),
            "voice panel opened for F4 source test");
    win.voice().ShowPreview(L"原始语音转写", L"原始语音转写");  // stops capture, keeps preview
    c.Check(press(VK_F4) && panel.visible() &&
                panel.source() == autoime::AiSource::kVoicePreview &&
                panel.input() == L"原始语音转写" && !win.voice().visible(),
            "F4 from voice transcript preview opens AI voice source");
    providerA.SetResponse(200, "语音整理后的文字");
    AiTestAccess::RunAction(raw, autoime::AiAction::kPolish);
    const bool vp_ok = poll_until(3000);
    const int writes_before_voice_return = doc.writes;
    press(VK_RETURN);  // returns to voice preview, not editor
    PumpMessages();
    c.Check(vp_ok && !panel.visible() && win.voice().visible() &&
                win.voice().text() == L"语音整理后的文字" &&
                doc.text == L"语音正文保持" && doc.writes == writes_before_voice_return,
            "voice action result returns to voice preview with zero editor writes");
    press(VK_F2);  // restores original transcript inside voice preview
    c.Check(win.voice().text() == L"原始语音转写", "voice preview original transcript recoverable");
    raw->ClosePanel(true);
  }

  // Real window rendering: input and location labels draw non-background pixels.
  {
    doc.text = L"渲染校验原文";
    doc.sel_start = 0;
    doc.sel_end = 6;
    raw->ClosePanel(true);
    SetFocus(host);
    BOOL pe = FALSE;
    raw->OnPreservedKey(static_cast<ITfContext*>(&doc), kTestAiKeyGuid, &pe);
    HWND wnd = win.hwnd();
    c.Check(wnd != nullptr && panel.visible(), "window visible for render check");
    RECT client{};
    GetClientRect(wnd, &client);
    HDC screen_dc = GetDC(wnd);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HBITMAP bmp = CreateCompatibleBitmap(screen_dc, client.right - client.left, client.bottom - client.top);
    HGDIOBJ old = SelectObject(mem_dc, bmp);
    SendMessageW(wnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(mem_dc), PRF_CLIENT);
    auto count_nonwhite = [&](const RECT& r) {
      int cnt = 0;
      for (int y = r.top + 4; y < r.bottom - 4; y += 2) {
        for (int x = r.left + 4; x < r.right - 4; x += 2) {
          const COLORREF px = GetPixel(mem_dc, x, y);
          if (px != CLR_INVALID && (GetRValue(px) < 220 || GetGValue(px) < 220 || GetBValue(px) < 220))
            ++cnt;
        }
      }
      return cnt;
    };
    c.Check(count_nonwhite(panel.layout().input) > 10, "input text rendered in panel input rect");
    c.Check(count_nonwhite(panel.layout().location_text) > 5, "location label rendered in panel");
    SelectObject(mem_dc, old);
    DeleteObject(bmp);
    DeleteDC(mem_dc);
    ReleaseDC(wnd, screen_dc);
    raw->ClosePanel(true);
  }

  providerA.Stop();
  aaid.Stop();
  return c.failures;
}

int TestAiCommitFixture(int* checks) {
  Checker c{checks, 0};
  using namespace autoime;
  using namespace autoime::test;

  const std::string scratch = ScratchDir("commit");
  ScopeExit cleanup_scratch{[&] { RemoveDirRecursive(scratch); }};
  const std::string profile = AiFixtureCloneProfile("aicom");
  ScopeExit cleanup_profile{[&] { AiFixtureRemoveTree(profile); }};
  const std::string ini_path = scratch + "\\settings.ini";
  const std::string cfg_path = scratch + "\\ai-daemon.at";

  ControlledProvider fake_aaid, upstream;
  c.Check(fake_aaid.Start() && upstream.Start(), "commit providers started");
  fake_aaid.SetFakeAaid(true, "{\"models\":[{\"provider\":\"loc\",\"model\":\"m-local\"}]}");
  fake_aaid.SetResponse(200, "默认改写结果");
  MakeAaidConfigFile(cfg_path, "127.0.0.1:1", upstream.base_url(), upstream.base_url());
  EnvVarGuard aaid_cfg_env(L"AUTOIME_AAID_CONFIG");
  aaid_cfg_env.Set(Utf8Local(cfg_path).c_str());

  UserSettings us;
  us.ai_local_provider = "loc";
  us.ai_local_model = "m-local";
  us.ai_daemon_url = fake_aaid.url();
  std::string serr;
  c.Check(SaveUserSettings(ini_path, &us, &serr), "commit settings saved");
  SettingsFileGuard settings_guard(ini_path);

  HWND host = CreateForegroundHostWindow();
  c.Check(host != nullptr && GetForegroundWindow() == host && GetFocus() == host,
          "commit foreground host ready");
  ScopeExit close_host{[&] { if (host) DestroyWindow(host); PumpMessages(); }};

  FakeDoc doc(L"");
  ThreadMgrObj tm(&doc);
  CTextService* raw = AiTestAccess::New(&tm, true);
  ScopeExit cleanup_service{[&] { AiTestAccess::Destroy(raw); }};

  RimeEngine& engine = AiTestAccess::Engine(raw);
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  engine.SetRemoteInstance("aicom-" + std::to_string(GetCurrentProcessId()));
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  std::string engine_err;
  const bool engine_ready = engine.EnsureReady(&engine_err);
  if (!engine_ready) std::printf("FAIL commit engine err=%s\n", engine_err.c_str());
  c.Check(engine_ready, "commit shared owner ready");
  AiTestAccess::CreateSession(raw);
  const uintptr_t session = AiTestAccess::Session(raw);
  auto& win = AiTestAccess::Win(raw);
  auto& panel = AiTestAccess::Panel(raw);
  ITfContext* ctx = static_cast<ITfContext*>(&doc);

  auto poll_preview = [&](int timeout_ms) {
    const uint64_t deadline = NowMs() + timeout_ms;
    while (NowMs() < deadline) {
      AiTestAccess::Poll(raw);
      if (panel.state() == autoime::AiPanel::State::Preview) return true;
      if (panel.state() == autoime::AiPanel::State::Error) return false;
      PumpMessages();
      Sleep(10);
    }
    return false;
  };
  auto press = [&](WPARAM vk) {
    AiTestAccess::ClearKeyGuard(raw);
    BOOL te = FALSE, de = FALSE;
    raw->OnTestKeyDown(ctx, vk, 0, &te);
    raw->OnKeyDown(ctx, vk, 0, &de);
    return te == TRUE && de == TRUE;
  };
  auto type = [&](const char* keys) {
    return TypeAsciiThroughService(raw, ctx, keys);
  };
  auto learned_now = [&](const std::wstring& cand_text) {
    RimeEngine::Snapshot s;
    if (!engine.GetContext(session, &s) || s.highlighted < 0 ||
        static_cast<size_t>(s.highlighted) >= s.candidates.size() ||
        s.candidates[s.highlighted] != cand_text)
      return -999;
    AiCandidateRead r;
    if (!engine.ReadCompleteCandidate(session, s.version, s.highlighted,
                                      s.candidates[s.highlighted], &r))
      return -999;
    return r.learned_count;
  };
  auto reset_comp = [&]() {
    raw->ClosePanel(true);
    AiTestAccess::CancelComposition(raw);
    engine.ClearComposition(session);
    doc.reject_write = false;
    doc.reject_request = false;
    AiTestAccess::SetCandidateVersion(raw, 0);
    doc.text.clear();
    doc.sel_start = doc.sel_end = 0;
  };

  // Seed one learning record for 你好 so learned_count baseline is a real positive integer.
  {
    reset_comp();
    SetFocus(host);
    c.Check(type("nihao"), "type nihao to seed learning");
    RimeEngine::Snapshot s;
    const bool seed_ctx = engine.GetContext(session, &s) &&
        !s.candidates.empty() && s.candidates[0] == L"你好";
    c.Check(seed_ctx, "nihao default top candidate is 你好");
    if (!seed_ctx) return c.failures;
    const uint64_t v = s.version;
    c.Check(engine.SelectCandidateOnPage(session, 0, v), "seed select candidate 0");
    bool has = false;
    engine.TakeCommit(session, &has);
    reset_comp();
  }

  // 1. Candidate AI rewrite never learns original candidate; normal Space does learn.
  {
    reset_comp();
    doc.writes = 0;
    SetFocus(host);
    c.Check(type("nihao"), "type nihao for rewrite learning test");
    RimeEngine::Snapshot s;
    c.Check(engine.GetContext(session, &s), "nihao page available");
    AiCandidateRead r0;
    c.Check(engine.ReadCompleteCandidate(session, s.version, s.highlighted,
                                         s.candidates[s.highlighted], &r0) &&
                r0.learned_count >= 1,
            "baseline learned count for original word is positive");
    const int learned_base = r0.learned_count;
    c.Check(press(VK_F4) && panel.visible(), "open F4 on complete candidate for rewrite");
    fake_aaid.SetResponse(200, "AI改写后的句子");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    c.Check(poll_preview(3000), "rewrite preview ready");
    // Real Return key sink sequence: OnTestKeyDown + OnKeyDown accepts once.
    BOOL te = FALSE, de = FALSE;
    raw->OnTestKeyDown(ctx, VK_RETURN, 0, &te);
    raw->OnKeyDown(ctx, VK_RETURN, 0, &de);
    c.Check(te && de, "Enter accepted once on preview");
    c.Check(!panel.visible() && AiTestAccess::Composition(raw) == nullptr &&
                doc.text == L"AI改写后的句子",
            "candidate rewrite writes once into composition without original select");
    const int writes_after = doc.writes;
    // Repeat Enter (both auto-repeat and a second Down without KeyUp) must not write again.
    raw->OnTestKeyDown(ctx, VK_RETURN, 1L << 30, &te);
    raw->OnKeyDown(ctx, VK_RETURN, 1L << 30, &de);
    c.Check(doc.writes == writes_after && doc.text == L"AI改写后的句子",
            "auto-repeat Enter after accept writes zero more times");
    raw->OnKeyUp(ctx, VK_RETURN, 0, &de);
    AiTestAccess::ClearKeyGuard(raw);

    reset_comp();
    doc.writes = 0;
    type("nihao");
    const int learned_after_rewrite = learned_now(L"你好");
    c.Check(learned_after_rewrite == learned_base,
            "AI candidate rewrite leaves original candidate learning unchanged");
    press(VK_SPACE);  // normal original word selection -> learns
    reset_comp();
    doc.writes = 0;
    type("nihao");
    const int learned_after_normal = learned_now(L"你好");
    c.Check(learned_after_normal > learned_base,
            "positive control: normal original selection increases learning");
    reset_comp();
  }

  // 2. Selection replacement once, caret parked after text, repeated Enter no-op; Esc restores.
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"前缀旧选区后缀";
    doc.sel_start = 2;
    doc.sel_end = 5;  // 旧选区
    SetFocus(host);
    c.Check(AiTestAccess::OpenAi(raw, ctx) && panel.source() == autoime::AiSource::kSelection &&
                panel.input() == L"旧选区",
            "selection captured for replacement");
    fake_aaid.SetResponse(200, "新选区");
    AiTestAccess::RunAction(raw, autoime::AiAction::kPolish);
    c.Check(poll_preview(3000), "selection rewrite preview ready");
    press(VK_RETURN);
    c.Check(!panel.visible() && doc.text == L"前缀新选区后缀" &&
                doc.sel_start == 5 && doc.sel_end == 5,
            "selection replaced once and caret placed after new text");
    const int writes_after_sel = doc.writes;
    press(VK_RETURN);
    c.Check(doc.text == L"前缀新选区后缀" && doc.writes == writes_after_sel,
            "selection accept idempotent for repeated Enter");

    doc.sel_start = 2;
    doc.sel_end = 5;
    const std::wstring text_at_esc_open = doc.text;
    c.Check(AiTestAccess::OpenAi(raw, ctx), "reopen on selection for Esc test");
    fake_aaid.SetResponse(200, "不该写入的结果");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    c.Check(poll_preview(3000), "preview ready before Esc cancel");
    const int writes_before_esc = doc.writes;
    bool esc_hit = press(VK_ESCAPE);
        c.Check(esc_hit && !panel.visible() &&
                doc.text == text_at_esc_open && doc.writes == writes_before_esc &&
                doc.sel_start == 2 && doc.sel_end == 5,
            "Esc cancels preview and preserves exact original selection");
  }

  // 3. Same-length external text mutation before confirm -> zero AI writes.
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"前面原选区文后面";
    doc.sel_start = 2;
    doc.sel_end = 6;  // 原选区文 (4 chars)
    SetFocus(host);
    c.Check(AiTestAccess::OpenAi(raw, ctx), "open selection for same-length mutation test");
    fake_aaid.SetResponse(200, "AI替换内容");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    c.Check(poll_preview(3000), "preview ready before same-length mutation");
    const std::wstring mutated = L"前面外选区文后面";  // same length, same endpoints
    doc.text = mutated;
    const int writes_before = doc.writes;
    AiTestAccess::ClearKeyGuard(raw);
    BOOL eaten = FALSE;
    raw->OnKeyDown(ctx, VK_RETURN, 0, &eaten);
    c.Check(doc.text == mutated && doc.writes == writes_before,
            "same-length external text replacement blocks stale confirm");
    raw->ClosePanel(true);
  }

  // 4. Candidate composition version change after preview -> Enter writes zero AI text.
  {
    reset_comp();
    doc.writes = 0;
    SetFocus(host);
    type("nihao");
    c.Check(press(VK_F4) && panel.visible(), "candidate AI open for version change test");
    fake_aaid.SetResponse(200, "过期版本改写");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    c.Check(poll_preview(3000), "preview ready before candidate change");
    c.Check(engine.ProcessKey(session, 'x', 0), "engine composition continues after preview");
    RimeEngine::Snapshot changed;
    engine.GetContext(session, &changed);
    AiTestAccess::SetCandidateVersion(raw, changed.version);  // TSF candidate page refreshed
    const std::wstring text_before_enter = doc.text;
    const int writes_before = doc.writes;
    AiTestAccess::ClearKeyGuard(raw);
    BOOL eaten = FALSE;
    raw->OnKeyDown(ctx, VK_RETURN, 0, &eaten);
    c.Check(doc.text.find(L"过期版本改写") == std::wstring::npos &&
                doc.text == text_before_enter && doc.writes == writes_before,
            "stale candidate version never writes AI result over document");
    // Stronger assertion: result text must not appear anywhere in document.
    c.Check(doc.text.find(L"过期版本改写") == std::wstring::npos,
            "stale candidate result text absent from editor");
    reset_comp();
  }

  // 5. Host rejects write on candidate confirm -> original composition & origin kept, zero learning.
  {
    reset_comp();
    doc.writes = 0;
    SetFocus(host);
    type("nihao");
    c.Check(press(VK_F4) && panel.visible(), "candidate AI open for write-failure test");
    fake_aaid.SetResponse(200, "写失败时不应出现的文本");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    c.Check(poll_preview(3000), "preview ready before host write rejection");
    doc.reject_write = true;
    AiTestAccess::ClearKeyGuard(raw);
    BOOL eaten = FALSE;
    raw->OnKeyDown(ctx, VK_RETURN, 0, &eaten);
    c.Check(doc.text.find(L"写失败时不应出现的文本") == std::wstring::npos,
            "host SetText rejection keeps AI text out of document");
    c.Check(AiTestAccess::Composition(raw) != nullptr,
            "failed commit keeps composition available for recovery");
    doc.reject_write = false;
    AiTestAccess::Restore(raw, ctx);
    reset_comp();
    c.Check(doc.text.empty() && AiTestAccess::Composition(raw) == nullptr,
            "Esc/origin recovery after failed write restores clean original");
  }

  // 6. Ask explicit insert via Insert button and keyboard Ctrl+Enter, once only,
  // never learning into Rime.
  auto compose_nihao_learn = [&]() {
    reset_comp();
    SetFocus(host);
    type("nihao");
    return learned_now(L"你好");
  };
  const int ask_learn_base = compose_nihao_learn();
  c.Check(ask_learn_base >= 1, "Ask baseline learned_count positive");
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"问题前缀后缀";
    doc.sel_start = doc.sel_end = 4;
    SetFocus(host);
    BOOL pe = FALSE;
    raw->OnPreservedKey(ctx, kTestAiKeyGuid, &pe);
    c.Check(pe && panel.visible() && panel.source() == autoime::AiSource::kQuestion,
            "open question panel for explicit insert");
    panel.InsertText(L"AutoInput 怎么用");
    fake_aaid.SetResponse(200, "显式插入的回答");
    AiTestAccess::RunAction(raw, autoime::AiAction::kAsk);
    c.Check(poll_preview(3000), "explicit-insert Ask preview ready");
    ClickRect(win.hwnd(), panel.layout().insert);
    c.Check(!panel.visible() &&
                doc.text == L"问题前缀显式插入的回答后缀",
            "Insert button inserts answer once at original target");
    const int w = doc.writes;
    AiTestAccess::Accept(raw, true);
    c.Check(doc.writes == w && doc.text == L"问题前缀显式插入的回答后缀",
            "second accept call after close writes zero");
    c.Check(compose_nihao_learn() == ask_learn_base,
            "Ask button insert leaves learned_count unchanged");
  }
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"键盘前缀后缀";
    doc.sel_start = doc.sel_end = 4;
    SetFocus(host);
    BOOL pe = FALSE;
    raw->OnPreservedKey(ctx, kTestAiKeyGuid, &pe);
    panel.InsertText(L"键盘插入问题");
    fake_aaid.SetResponse(200, "键盘插入答案");
    AiTestAccess::RunAction(raw, autoime::AiAction::kAsk);
    const bool kp_ok = poll_preview(3000);
    KeyEvent kce{}; kce.vk = VK_RETURN; kce.mods.ctrl = true;
    AiTestAccess::ClearKeyGuard(raw);
    const bool ate_ce = AiTestAccess::AiKey(raw, ctx, kce, true);
    c.Check(kp_ok && ate_ce && !panel.visible() &&
                doc.text == L"键盘前缀键盘插入答案后缀" &&
                compose_nihao_learn() == ask_learn_base,
            "keyboard Ctrl+Enter inserts Ask once with zero learning");
  }

  // 6b. Preserved key Ctrl+Shift+F4 toggles closed; Ctrl+V/Ctrl+Z in question input
  // never close panel or leak into editor (F-02).
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"编辑器原稿正文";
    doc.sel_start = doc.sel_end = 4;
    SetFocus(host);
    BOOL pe1 = FALSE, pe2 = FALSE;
    raw->OnPreservedKey(ctx, kTestAiKeyGuid, &pe1);
    c.Check(pe1 == TRUE && panel.visible() && panel.focus_input(),
            "first preserved Ctrl+Shift+F4 opens question input");
    raw->OnPreservedKey(ctx, kTestAiKeyGuid, &pe2);
    c.Check(pe2 == TRUE && !panel.visible() &&
                doc.text == L"编辑器原稿正文" && doc.writes == 0,
            "second preserved Ctrl+Shift+F4 closes panel with zero editor writes");

    BOOL pe3 = FALSE;
    raw->OnPreservedKey(ctx, kTestAiKeyGuid, &pe3);
    c.Check(pe3 == TRUE && panel.visible() && panel.focus_input(),
            "reopen question input for Ctrl paste test");
    const bool clip_ok = WriteClipboardTextWide(L"面板粘贴词");
    KeyEvent kv{}; kv.vk = 'V'; kv.mods.ctrl = true;
    AiTestAccess::ClearKeyGuard(raw);
    const bool ate_v = AiTestAccess::AiKey(raw, ctx, kv, true);
    c.Check(clip_ok && ate_v && panel.visible() &&
                panel.input().find(L"面板粘贴词") != std::wstring::npos &&
                doc.text == L"编辑器原稿正文" && doc.writes == 0,
            "Ctrl+V pastes into question input without closing panel or editor write");
    KeyEvent kz{}; kz.vk = 'Z'; kz.mods.ctrl = true;
    const bool ate_z = AiTestAccess::AiKey(raw, ctx, kz, true);
    c.Check(ate_z && panel.visible() &&
                doc.text == L"编辑器原稿正文" && doc.writes == 0,
            "unhandled Ctrl+Z is consumed without closing panel or editor undo");
    bool drained = false;
    for (int i = 0; i < 40; ++i) {
      if (AiTestAccess::AiPending(raw) == 0 && autoime::AiActiveWorkerCount() == 0) {
        drained = true;
        break;
      }
      Sleep(50);
      PumpMessages();
    }
    c.Check(drained, "cancelled/replaced AI jobs drain and active worker count returns to 0");
    raw->ClosePanel(true);
  }

  // 7. Out-of-order two requests: old slow response cannot overwrite newer result.
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"乱序测试原文";
    doc.sel_start = 0;
    doc.sel_end = static_cast<LONG>(doc.text.size());
    SetFocus(host);
    fake_aaid.SetResponse(200, "第一份慢速旧结果");
    fake_aaid.SetDelayMs(500);
    c.Check(AiTestAccess::OpenAi(raw, ctx), "open AI for out-of-order test");
    const int chat_start = fake_aaid.CountForPath("/v1/chat/completions");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    const uint64_t deadline = NowMs() + 2000;
    while (fake_aaid.CountForPath("/v1/chat/completions") == chat_start &&
           NowMs() < deadline) {
      Sleep(10);
      PumpMessages();
    }
    c.Check(fake_aaid.CountForPath("/v1/chat/completions") == chat_start + 1,
            "first slow request reached provider before second action");
    fake_aaid.SetDelayMs(0);
    fake_aaid.SetResponse(200, "第二份快速新结果");
    AiTestAccess::RunAction(raw, autoime::AiAction::kPolish);
    c.Check(poll_preview(2000) && panel.result() == L"第二份快速新结果",
            "second fast request previewed first");
    Sleep(650);  // let the first slow request finish in background
    for (int k = 0; k < 5; ++k) {
      AiTestAccess::Poll(raw);
      Sleep(10);
    }
    c.Check(panel.visible() && panel.result() == L"第二份快速新结果" &&
                doc.text == L"乱序测试原文" &&
                fake_aaid.CountForPath("/v1/chat/completions") >= chat_start + 2,
            "late first response discarded and never overwrites second result");
    raw->ClosePanel(true);
    fake_aaid.SetDelayMs(0);
  }

  // 8. Focus loss during in-flight request cancels and never writes later result.
  {
    reset_comp();
    doc.writes = 0;
    doc.text = L"切焦保护正文";
    doc.sel_start = 0;
    doc.sel_end = 6;
    SetFocus(host);
    fake_aaid.SetDelayMs(500);
    fake_aaid.SetResponse(200, "切焦后迟到结果");
    c.Check(AiTestAccess::OpenAi(raw, ctx), "open AI before focus loss");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    const uint64_t deadline = NowMs() + 1500;
    const int before_calls = fake_aaid.CountForPath("/v1/chat/completions");
    while (fake_aaid.CountForPath("/v1/chat/completions") == before_calls &&
           NowMs() < deadline)
      Sleep(10);
    raw->OnSetFocus(FALSE);  // TSF deactivation/focus loss callback
    c.Check(!panel.visible() && AiTestAccess::RequestId(raw) == 0,
            "focus loss closes AI panel and drops active request id");
    Sleep(600);
    AiTestAccess::Poll(raw);
    c.Check(!panel.visible() && doc.text == L"切焦保护正文",
            "late response after focus loss never appears in editor");
    raw->OnSetFocus(TRUE);
    SetFocus(host);
    SetForegroundWindow(host);
    PumpMessages();
    fake_aaid.SetDelayMs(0);
  }

  // 9. Classic Edit HWND selection replacement via EM_REPLACESEL and readonly refusal.
  {
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", L"经典选区原文",
                                WS_CHILD | WS_VISIBLE | ES_LEFT,
                                10, 60, 300, 26, host, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    c.Check(edit != nullptr, "classic edit control created");
    AiTestAccess::SimFocusService::SimClassicHwnd() = edit;
    ScopeExit clear_sim_c{[] { AiTestAccess::SimFocusService::SimClassicHwnd() = nullptr; }};
    SendMessageW(edit, EM_SETSEL, 0, 4);  // 经典选区 (indices 0..4)
    doc.text = L"经典选区原文";
    doc.sel_start = 0;
    doc.sel_end = 4;
    SetFocus(edit);
    PumpMessages();
    c.Check(AiTestAccess::OpenAi(raw, ctx), "AI opens on classic Edit selection");
    fake_aaid.SetResponse(200, "经典替换稿");
    AiTestAccess::RunAction(raw, autoime::AiAction::kCorrect);
    c.Check(poll_preview(3000), "classic Edit rewrite preview ready");
    AiTestAccess::ClearKeyGuard(raw);
    BOOL eaten = FALSE;
    raw->OnKeyDown(ctx, VK_RETURN, 0, &eaten);
    c.Check(!panel.visible() && ReadEditText(edit) == L"经典替换稿原文",
            "classic Edit EM_REPLACESEL replaces selected text once");
    // Readonly classic edit must refuse to open.
    HWND ro_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"Edit", L"只读文本",
                                   WS_CHILD | WS_VISIBLE | ES_LEFT | ES_READONLY,
                                   10, 100, 300, 26, host, nullptr,
                                   GetModuleHandleW(nullptr), nullptr);
    AiTestAccess::SimFocusService::SimClassicHwnd() = ro_edit;
    SetFocus(ro_edit);
    PumpMessages();
    c.Check(!AiTestAccess::OpenAi(raw, ctx) && !panel.visible(),
            "readonly classic Edit refuses AI open");
    SetFocus(host);
    DestroyWindow(edit);
    DestroyWindow(ro_edit);
    PumpMessages();
  }

  // Upstream provider was only referenced in config boundary checks; fake_aaid
  // served all chat traffic and no unexpected direct upstream requests leaked.
  c.Check(upstream.CountForPath("/v1/chat/completions") == 0,
          "adapter only contacts aaid, never provider base_url directly");

  fake_aaid.Stop();
  upstream.Stop();
  return c.failures;
}
