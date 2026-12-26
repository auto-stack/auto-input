// PLAN-026 F4 assistant fixture cases: ai_actions, ai_routing, ai_commit.
// Runs against prebuilt Debug binaries only (no compilation in test bodies).
// Uses isolated profiles/settings and cleans up all spawned children/windows.
#include "../ime.h"

#include <algorithm>
#include <chrono>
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
#include "learning_snapshot.h"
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

  ITfCompartmentMgr* keyboard = nullptr;
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_ITfCompartmentMgr && keyboard) return keyboard->QueryInterface(id, out);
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
  ITfCompartmentMgr* keyboard = nullptr;
  STDMETHODIMP QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == IID_ITfCompartmentMgr && keyboard) return keyboard->QueryInterface(id, out);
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

// PLAN-020 uses this file's TSF document and range implementation. Keep the
// real language-bar command, key sink, scope checks, owner and edit callback.
int TestStrokeEditFixture(int* checks) {
  struct Keyboard final : public ITfCompartmentMgr, public ITfCompartment {
    bool disabled = false;
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
      *out = nullptr;
      if (id == IID_IUnknown || id == IID_ITfCompartmentMgr) *out = static_cast<ITfCompartmentMgr*>(this);
      if (id == IID_ITfCompartment) *out = static_cast<ITfCompartment*>(this);
      return *out ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP GetCompartment(REFGUID id, ITfCompartment** out) override {
      *out = nullptr;
      if (id != GUID_COMPARTMENT_KEYBOARD_DISABLED) return E_NOINTERFACE;
      *out = this;
      return S_OK;
    }
    STDMETHODIMP ClearCompartment(TfClientId, REFGUID) override { return E_NOTIMPL; }
    STDMETHODIMP EnumCompartments(IEnumGUID**) override { return E_NOTIMPL; }
    STDMETHODIMP SetValue(TfClientId, const VARIANT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetValue(VARIANT* out) override {
      VariantInit(out);
      out->vt = VT_I4;
      out->lVal = disabled;
      return S_OK;
    }
  } thread_keyboard, context_keyboard;
  Checker c{checks, 0};
  const auto profile = AiFixtureCloneProfile("stroke");
  c.Check(!profile.empty(), "stroke isolated profile");
  if (profile.empty()) return c.failures;
  ScopeExit cleanup_profile{[&] { AiFixtureRemoveTree(profile); }};
  SettingsFileGuard settings(profile + "\\settings.ini");
  // Bind the backup to the same isolated installation as the TSF owner.
  // The already-compiled profile is prepared before the case begins.
  std::string installation_id, error;
  learning_fixture::Rows before, after, control;
  RimeEngine inspector;
  inspector.SetModuleDir(AiFixtureExeDir());
  inspector.SetPaths(AiFixtureResourcesDir(), profile);
  const bool ready = inspector.EnsureReady(&error) && !inspector.fallback() &&
                     inspector.schema() == "autoime_pinyin";
  inspector.Shutdown();
  const bool empty = ready && learning_fixture::SnapshotLearning(
      inspector, "before-stroke", &installation_id, &before) && before.empty();
  c.Check(empty, "stroke isolated learning backup starts empty");
  if (!empty) return c.failures;
  FakeDoc doc(L"甲乙");
  ThreadMgrObj tm(&doc);
  tm.keyboard = &thread_keyboard;
  doc.keyboard = &context_keyboard;
  CTextService* service = AiTestAccess::New(&tm, true);
  ScopeExit cleanup_service{[&] { AiTestAccess::Destroy(service); }};
  RimeEngine& engine = AiTestAccess::Engine(service);
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  const std::string instance = "stroke-" + std::to_string(GetCurrentProcessId());
  engine.SetRemoteInstance(instance);
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  c.Check(engine.EnsureReady(&error) && !engine.fallback(), "stroke isolated owner");
  if (!engine.ready()) return c.failures;
  ScopeExit shutdown{[&] { if (engine.ready()) engine.ShutdownOwner(&error); }};
  auto& window = AiTestAccess::Win(service);
  auto& picker = window.stroke();
  doc.sel_start = doc.sel_end = 1;
  const auto denied = [&] {
    return !service->OpenStrokeChoices() && !picker.visible() && doc.text == L"甲乙";
  };
  doc.readonly = true;
  c.Check(denied(), "stroke read-only");
  doc.readonly = false;
  thread_keyboard.disabled = true;
  c.Check(denied(), "stroke thread keyboard disabled");
  thread_keyboard.disabled = false;
  context_keyboard.disabled = true;
  c.Check(denied(), "stroke context keyboard disabled with thread enabled");
  context_keyboard.disabled = false;
  doc.keyboard = nullptr;
  c.Check(denied(), "stroke cannot verify context keyboard");
  doc.keyboard = &context_keyboard;
  for (InputScope kind : {IS_PASSWORD, IS_NUMERIC_PIN, IS_ALPHANUMERIC_PIN}) {
    ScopeProp scope(kind);
    doc.has_scope = true;
    doc.scope_prop_ = &scope;
    c.Check(denied(), "stroke password/PIN");
    doc.has_scope = false;
    doc.scope_prop_ = nullptr;
  }
  doc.sel_end = 2;
  c.Check(denied(), "stroke nonempty selection");
  doc.sel_end = 1;
  const auto send = [&](WPARAM vk) {
    BOOL eaten = FALSE;
    const auto version = picker.version();
    c.Check(service->OnTestKeyDown(&doc, vk, 0, &eaten) == S_OK && eaten &&
            version == picker.version(), "stroke preview");
    eaten = FALSE;
    c.Check(service->OnKeyDown(&doc, vk, 0, &eaten) == S_OK && eaten, "stroke apply");
  };
  enum Replay { kMove, kThreadDisabled, kContextDisabled, kQueryDisabled,
                kRejectWrite, kFocusLost, kMouseDisabled, kConfirm };
  for (Replay replay : {kMove, kThreadDisabled, kContextDisabled, kQueryDisabled,
                        kRejectWrite, kFocusLost, kMouseDisabled, kConfirm}) {
    doc.sel_start = doc.sel_end = 1;
    c.Check(service->OpenStrokeChoices() && picker.visible(), "stroke menu opens");
    if (!picker.visible()) break;
    for (const char key : std::string("SZSZH")) send(key);
    c.Check(picker.items() == std::vector<std::wstring>{L"冋", L"册", L"凹"} &&
            doc.text == L"甲乙", "stroke owner query cannot write");
    send(VK_RIGHT); send(VK_RIGHT);
    if (replay == kMove) doc.sel_end = 2;
    if (replay == kThreadDisabled) thread_keyboard.disabled = true;
    if (replay == kContextDisabled || replay == kQueryDisabled) context_keyboard.disabled = true;
    if (replay == kRejectWrite) doc.reject_write = true;
    if (replay == kFocusLost || replay == kMouseDisabled) {
      RECT r = picker.layout().items[2];
      LPARAM point = MAKELPARAM(r.left + 1, r.top + 1);
      SendMessageW(window.hwnd(), WM_LBUTTONDOWN, 0, point);
      if (replay == kMouseDisabled) context_keyboard.disabled = true;
      else service->OnSetFocus(FALSE);
      SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, point);
      if (replay == kFocusLost) service->OnSetFocus(TRUE);
    } else if (replay == kQueryDisabled) {
      send('H');
    } else {
      send(VK_RETURN);
    }
    if (context_keyboard.disabled) {
      c.Check(!picker.visible() && picker.items().empty() && doc.text == L"甲乙" &&
              doc.sel_start == 1 && doc.sel_end == 1,
              "stroke revoked context invalidates lookup, Enter and captured click");
    }
    doc.reject_write = false;
    thread_keyboard.disabled = false;
    context_keyboard.disabled = false;
    c.Check(!picker.visible() && doc.text == (replay == kConfirm ? L"甲凹乙" : L"甲乙"),
            "stroke commits only to original target");
  }
  BOOL eaten = FALSE;
  c.Check(service->OnKeyDown(&doc, VK_RETURN, 1L << 30, &eaten) == S_OK && eaten &&
          doc.text == L"甲凹乙" && doc.sel_start == 2 && doc.sel_end == 2,
          "stroke auto-repeat does not duplicate confirmed character");
  const bool stopped = engine.ShutdownOwner(&error) && learning_fixture::OwnerExited(instance);
  shutdown.fn = nullptr;
  c.Check(stopped, "stroke owner flushed and released its profile");
  if (!stopped) return c.failures;
  const bool captured = learning_fixture::SnapshotLearning(
      inspector, "after-stroke", &installation_id, &after);
  c.Check(captured && after == before && after.empty(),
          "confirmed stroke edit leaves the complete learning database empty");

  // Positive control on that very profile: a normal pinyin confirmation
  // must produce one visible raw row, including its exact reading and count.
  RimeEngine pinyin;
  pinyin.SetModuleDir(AiFixtureExeDir());
  pinyin.SetPaths(AiFixtureResourcesDir(), profile);
  const bool selected = pinyin.EnsureReady(&error) && !pinyin.fallback() &&
                        learning_fixture::OrdinaryPinyinControl(pinyin);
  pinyin.Shutdown();
  const bool learned = selected && learning_fixture::SnapshotLearning(
      pinyin, "stroke-pinyin-control", &installation_id, &control);
  c.Check(learned && control.size() == 1 && control.front().rfind("ni hao \t你好\tc=1 ", 0) == 0,
          "ordinary pinyin control is visible in the same profile");
  std::printf("STROKE_LEARNING before=%zu after_submit=%zu ordinary_pinyin=%zu captured=%d\n",
              before.size(), after.size(), control.size(), captured && learned);
  return c.failures;
}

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

  // PLAN-027 F-03 regression: voice Preview over an active pinyin composition
  // still opens kVoicePreview (not kCandidate) and Esc returns to voice preview.
  {
    raw->ClosePanel(true);
    AiTestAccess::CancelComposition(raw);
    engine.ClearComposition(session);
    doc.text = L"";
    doc.sel_start = doc.sel_end = 0;
    SetFocus(host);
    c.Check(TypeAsciiThroughService(raw, static_cast<ITfContext*>(&doc), "nihao"),
            "F-03 typed pinyin composition before voice");
    c.Check(AiTestAccess::Composition(raw) != nullptr,
            "F-03 active composition exists before voice open");
    c.Check(AiTestAccess::OpenTsfPanel(raw, static_cast<ITfContext*>(&doc), PanelKind::Voice),
            "F-03 voice panel opened over composition");
    win.voice().ShowPreview(L"组合上语音定稿", L"组合上语音定稿");
    c.Check(press(VK_F4) && panel.visible() &&
                panel.source() == autoime::AiSource::kVoicePreview &&
                panel.input() == L"组合上语音定稿",
            "F4 over composition voice preview selects voice source not candidate");
    providerA.SetResponse(200, "组合上整理后定稿");
    AiTestAccess::RunAction(raw, autoime::AiAction::kVoiceTidy);
    c.Check(poll_until(3000) && panel.result() == L"组合上整理后定稿",
            "voice tidy action executes and previews over active composition");
    c.Check(press(VK_RETURN) && !panel.visible() && win.voice().visible() &&
                win.voice().text() == L"组合上整理后定稿" &&
                AiTestAccess::Composition(raw) != nullptr &&
                doc.text.find(L"组合上整理后定稿") == std::wstring::npos,
            "tidy accept over composition returns to voice preview without early editor write");
    c.Check(press(VK_F2) && win.voice().text() == L"组合上语音定稿",
            "F2 over composition voice preview restores original transcript");
    raw->ClosePanel(true);
    AiTestAccess::CancelComposition(raw);
    engine.ClearComposition(session);
    doc.text = L"";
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

namespace {

bool WaitTestOwnerExit(const std::string& instance) {
  std::wstring mutex_name;
  if (!autoime::UserMutexName(instance, &mutex_name, nullptr)) return false;
  for (int i = 0; i < 150; ++i) {
    const HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, mutex_name.c_str());
    if (!h) return GetLastError() == ERROR_FILE_NOT_FOUND;
    CloseHandle(h);
    Sleep(20);
  }
  return false;
}

}  // namespace

int TestNeuralRankIdentityFixture(int* checks) {
  using namespace autoime;
  Checker c{checks, 0};
  const uint64_t t_start = NowMs();
  const std::wstring wmodel = WideEnv(L"AUTOIME_TEST_NEURAL_MODEL");
  const std::wstring wort = WideEnv(L"AUTOIME_TEST_NEURAL_ORT_LIB");
  EnvVarGuard nman(L"AUTOIME_NEURAL_MANIFEST");
  nman.Set(Utf8Local(AiFixtureResourcesDir() + "\\neural-model.json").c_str());
  EnvVarGuard ne(L"AUTOIME_NEURAL_ENABLE"); ne.Set(L"1");
  EnvVarGuard nm(L"AUTOIME_NEURAL_MODEL"); nm.Set(wmodel);
  EnvVarGuard no(L"AUTOIME_NEURAL_ORT_LIB"); no.Set(wort);
  EnvVarGuard nt(L"AUTOIME_NEURAL_TIMEOUT_MS"); nt.Set(L"50");

  const char* ext_prof = std::getenv("AUTOIME_TEST_NEURAL_PROFILE");
  const char* ext_inst = std::getenv("AUTOIME_TEST_NEURAL_INSTANCE");
  const bool use_ext_owner = ext_prof && *ext_prof && ext_inst && *ext_inst;
  const std::string profile = use_ext_owner ? std::string(ext_prof) : AiFixtureCloneProfile("nrid");
  ScopeExit cleanup_profile{[&] { if (!use_ext_owner) AiFixtureRemoveTree(profile); }};
  HWND host = CreateForegroundHostWindow();
  ScopeExit close_host{[&] { if (host) DestroyWindow(host); PumpMessages(); }};

  FakeDoc doc(L"");
  ThreadMgrObj tm(&doc);
  CTextService* s = AiTestAccess::New(&tm, true);
  ScopeExit cleanup_service{[&] { AiTestAccess::Destroy(s); }};
  ITfContext* ctx = static_cast<ITfContext*>(&doc);
  s->neural_enabled_override_ = 1;
  s->neural_supported_ = true;

  RimeEngine& engine = s->engine_;
  const std::string instance = use_ext_owner ? std::string(ext_inst) : ("nrid-" + std::to_string(GetCurrentProcessId()));
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  engine.SetRemoteInstance(instance);
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  std::string err;
  const uint64_t t_er = NowMs();
  c.Check(engine.EnsureReady(&err), "neural identity shared owner ready");
  std::printf("NEURAL_PREP_STAGES owner_ready_ms=%llu maintenance=%d\n", static_cast<unsigned long long>(NowMs() - t_er), engine.LastMaintenance());
  c.Check(AiTestAccess::CreateSession(s) != 0, "neural identity session created");
  const uintptr_t session = AiTestAccess::Session(s);

  auto reset_doc = [&](const char* keys) {
    s->CancelComposition();
    engine.ClearComposition(session);
    doc.text.clear();
    doc.sel_start = doc.sel_end = 0;
    doc.reject_write = false;
    s->engine_composing_ = false;
    s->neural_enabled_override_ = 1;
    s->neural_supported_ = true;
    return keys == nullptr || TypeAsciiThroughService(s, ctx, keys);
  };

  {
    NeuralViewModel vm;
    NeuralViewItem a, b;
    a.id = {77, 0, 7, "同形", "gong shi", "同形"};
    b.id = {77, 5, 7, "同形", "gong shi", "其他来源"};
    std::vector<NeuralViewItem> items = {b, a};
    vm.BeginRequest(1, 77, 3, 4, 0, 0, 0);
    c.Check(vm.Complete(1, 77, 0, 77, 3, 4, 0, 0, items, nullptr, false) == ViewApplyResult::kAppliedView,
            "same-text view applied");
    const NeuralViewItem* m0 = vm.MapSlot(0, 77, 3);
    const NeuralViewItem* m1 = vm.MapSlot(1, 77, 3);
    c.Check(m0 && m1 && m0->id.abs_index == 5 && m1->id.abs_index == 0 &&
                m0->id.genuine_text != m1->id.genuine_text,
            "same-text different-source slots map to distinct native identities");
    c.Check(vm.MapSlot(0, 78, 3) == nullptr, "stale version same-text MapSlot refused");
  }

  std::vector<PoolCandidate> watch_items;
  std::vector<int> watch_kind;  // 0 = unchanged, 1 = learned exactly once
  auto add_watch = [&](const PoolCandidate& pc, int kind) {
    watch_items.push_back(pc);
    watch_kind.push_back(kind);
  };

  // Live async rerank runs FIRST on the pristine profile (native leader still unlearned).
  {
    c.Check(reset_doc("gongshi"), "reset for live owner rerank");
    engine.NeuralSetContext(session, false, "拟录用名单正在");
    s->neural_context_live_ = true;
    s->neural_context_chars_ = 7;
    bool first_done = false;
    const uint64_t dl1 = NowMs() + 4000;
    while (NowMs() < dl1 && !first_done) {
      s->PollNeural();
      PumpMessages();
      Sleep(10);
      first_done = s->neural_view_.active() || s->neural_has_sug_ || s->neural_poll_diag_poll_status_ > 2 ||
                   (s->neural_poll_diag_req_status_ != 0 && s->neural_poll_diag_req_status_ != 1);
    }
    std::printf("NEURAL_FIRST_COLD_RESULT active=%d sug=%d poll_st=%d req_st=%d\n",
                s->neural_view_.active() ? 1 : 0, s->neural_has_sug_ ? 1 : 0,
                s->neural_poll_diag_poll_status_, s->neural_poll_diag_req_status_);
    c.Check(s->neural_view_.active() || s->neural_has_sug_, "cold live job produces view or suggestion without error");
    c.Check(reset_doc("gongshi"), "reset for warm live owner rerank");
    engine.NeuralSetContext(session, false, "拟录用名单正在");
    s->neural_context_live_ = true;
    s->neural_context_chars_ = 7;
    s->neural_last_attempt_version_ = 0;
    bool applied = false;
    const uint64_t dl = NowMs() + 3000;
    while (NowMs() < dl && !applied) {
      s->PollNeural();
      PumpMessages();
      Sleep(5);
      applied = s->neural_view_.active();
      if (!applied && s->neural_poll_diag_req_status_ != 0 && s->neural_poll_diag_req_status_ != 1) break;
    }
    RimeEngine::Snapshot after_live;
    c.Check(engine.GetContext(session, &after_live), "live owner rerank context readable");
    std::printf("NEURAL_LIVE_RERANK applied=%d version_match=%d req_st=%d poll_st=%d poll_view_n=%zu\n",
                applied ? 1 : 0, applied && s->candidate_version_ == after_live.version ? 1 : 0,
                s->neural_poll_diag_req_status_, s->neural_poll_diag_poll_status_, s->neural_poll_diag_view_count_);
    c.Check(applied && s->candidate_version_ == after_live.version,
            "warm owner async background rerank produces view bound to current snapshot version");
    c.Check(applied && !s->neural_has_sug_ && s->neural_view_.suggestion() == nullptr,
            "kReady active reranked view does not inject duplicate independent suggestion row");
    s->CancelComposition();
    engine.ClearComposition(session);
  }

  auto setup_view_order = [&](const char* keys, int highlight_view,
                              const std::vector<size_t>& desired_slots,
                              NeuralPool* pool_out) -> bool {
    if (!reset_doc(keys)) return false;
    NeuralPool pool;
    if (!s->engine_.EnumerateNeuralPool(session, &pool) || pool.status != NeuralPoolStatus::kOk ||
        pool.pool.size() < 4) return false;
    RimeEngine::Snapshot snap;
    if (!engine.GetContext(session, &snap) || snap.version != pool.version) return false;
    std::vector<size_t> order;
    for (size_t d : desired_slots) if (d < pool.pool.size()) order.push_back(d);
    for (size_t i = 0; i < pool.pool.size(); ++i) {
      if (std::find(order.begin(), order.end(), i) == order.end()) order.push_back(i);
    }
    std::vector<NeuralViewItem> vitems;
    for (size_t idx : order) {
      const PoolCandidate& pc = pool.pool[idx];
      NeuralViewItem vi;
      vi.id = {pool.version, pc.abs_index, pc.end_pos, pc.text, pc.reading, pc.genuine_text};
      vi.is_prediction = false;
      vitems.push_back(vi);
    }
    s->neural_view_.BeginRequest(9001, pool.version, s->generation_, s->neural_input_epoch_,
                                 s->neural_context_epoch_, snap.page_no, highlight_view);
    const ViewApplyResult r = s->neural_view_.Complete(
        9001, pool.version, s->neural_context_epoch_, snap.version, s->generation_,
        s->neural_input_epoch_, snap.page_no, highlight_view, vitems, nullptr, false);
    s->neural_job_id_ = 0;
    s->neural_req_version_ = 0;
    s->RedrawNeuralCandidateWindow();
    if (pool_out) *pool_out = pool;
    return r == ViewApplyResult::kAppliedView && s->neural_view_.active() &&
           s->candidate_version_ == pool.version;
  };

  auto pick_nonleader_indices = [&](int n) -> std::vector<size_t> {
    NeuralPool p;
    engine.EnumerateNeuralPool(session, &p);
    std::vector<size_t> out;
    for (size_t i = 0; i < p.pool.size() && static_cast<int>(out.size()) < n; ++i)
      if (p.pool[i].abs_index != 0 && p.pool[i].movable) out.push_back(i);
    return out;
  };
  c.Check(reset_doc("gongshi"), "reset before picking non-leader pool indices");
  const std::vector<size_t> nl = pick_nonleader_indices(10);
  c.Check(nl.size() >= 10, "at least 10 non-leader pool items available on gongshi");
  if (nl.size() >= 10) {
  const size_t i_click = nl[0], i_space = nl[1], i_digit1 = nl[2], i_digit3 = nl[3],
              i_enter = nl[4], i_fail = nl[5], i_retry = nl[6], i_keep = nl[7];

  // Pure view-model checks (synthetic, same-text different source).
  {
    NeuralViewModel vm;
    NeuralViewItem a, b;
    a.id.text = "同形"; a.id.version = 77; a.id.abs_index = 3; a.id.reading = "x";
    b.id.text = "同形"; b.id.version = 77; b.id.abs_index = 9; b.id.reading = "x";
    std::vector<NeuralViewItem> items = {b, a};
    vm.BeginRequest(5, 77, 3, 1, 1, 0, 0);
    c.Check(vm.Complete(5, 77, 1, 77, 3, 1, 0, 0, items, nullptr, false) == ViewApplyResult::kAppliedView,
            "synthetic view complete applies");
    const NeuralViewItem* m0 = vm.MapSlot(0, 77, 3);
    const NeuralViewItem* m1 = vm.MapSlot(1, 77, 3);
    c.Check(m0 && m1 && m0->id.abs_index == 9 && m1->id.abs_index == 3 && m0 != m1,
            "same-text slots map to distinct native identities");
    c.Check(vm.MapSlot(0, 78, 3) == nullptr, "stale version same-text MapSlot refused");
  }

  // 1) Mouse click on view slot 0 (distinct non-leader pool item).
  NeuralPool pool1;
  c.Check(setup_view_order("gongshi", 0, {i_click, 0, 1}, &pool1), "view built for mouse click");
  c.Check(pool1.observed.size() == pool1.raw_scanned && pool1.raw_scanned > 0 && pool1.has_leader,
          "remote neural pool IPC roundtrips observed scan list and has_leader");
  const PoolCandidate pc_click = pool1.pool[i_click];
  add_watch(pc_click, 1);
  const std::string expect_click = pc_click.text;
  s->SelectCandidate(0, s->candidate_version_);
  c.Check(doc.text == Utf8Local(expect_click) && s->composition_ == nullptr && !s->engine_composing_,
          "mouse click on view slot 0 commits original native candidate once");

  // 2) Space on view highlight slot 1 mapping to i_space (not native slot 1).
  NeuralPool pool2;
  c.Check(setup_view_order("gongshi", 1, {0, i_space, 2}, &pool2), "view built for space");
  s->RedrawNeuralCandidateWindow();
  const PoolCandidate pc_space = pool2.pool[i_space];

  c.Check(pc_space.abs_index != 0 && pc_space.text != pool2.pool[0].text,
          "space view highlight maps to non-fixed non-leader candidate");
  BOOL te = FALSE, de = FALSE;
  s->OnTestKeyDown(ctx, VK_SPACE, 0, &te);
  s->OnKeyDown(ctx, VK_SPACE, 0, &de);
  c.Check(de == TRUE && doc.text == Utf8Local(pc_space.text) && s->composition_ == nullptr,
          "space commits highlighted view slot's original native candidate");

  // 2b) Enter on view highlight slot 0 mapping to i_enter.
  NeuralPool poolE;
  c.Check(setup_view_order("gongshi", 0, {i_enter, 1, 2}, &poolE), "view built for Enter");

  c.Check(poolE.pool[i_enter].text != poolE.pool[0].text, "Enter test target differs from native highlight 0");
  s->OnTestKeyDown(ctx, VK_RETURN, 0, &te);
  s->OnKeyDown(ctx, VK_RETURN, 0, &de);
  c.Check(de == TRUE && doc.text == Utf8Local(poolE.pool[i_enter].text) && s->composition_ == nullptr,
          "unmodified Enter commits highlighted view slot identity once");

  // 3) Digits '1' and '3' map through view slots.
  NeuralPool pool3;
  c.Check(setup_view_order("gongshi", 0, {i_digit1, 1, 2}, &pool3), "view built for digit 1");

  s->OnTestKeyDown(ctx, '1', 0, &te);
  s->OnKeyDown(ctx, '1', 0, &de);
  c.Check(de == TRUE && doc.text == Utf8Local(pool3.pool[i_digit1].text) && s->composition_ == nullptr,
          "digit 1 selects view slot 0 mapped native candidate");

  c.Check(setup_view_order("gongshi", 0, {1, 2, i_digit3}, &pool3), "view built for digit 3");

  s->OnTestKeyDown(ctx, '3', 0, &te);
  s->OnKeyDown(ctx, '3', 0, &de);
  c.Check(de == TRUE && doc.text == Utf8Local(pool3.pool[i_digit3].text) && s->composition_ == nullptr,
          "digit 3 selects view slot 2 mapped native candidate");

  // Two unselected neighbor watch targets (never selected by any block).
  add_watch(pool3.pool[i_keep], 0);
  add_watch(pool3.pool[nl[9]], 0);

  // 4) Forget binding through reranked view on a learned candidate (not in watch list).
  {
    const std::string w_forget_text = pool3.pool[nl[8]].text;
    const uintptr_t seed_s = engine.CreateSession();
    for (const char ch : std::string("gongshi")) engine.ProcessKey(seed_s, static_cast<int>(ch), 0);
    NeuralPool sp; engine.EnumerateNeuralPool(seed_s, &sp);
    for (const auto& pc : sp.pool) {
      if (pc.text == w_forget_text) {
        NativeCandidateIdentity sid{sp.version, pc.abs_index, pc.end_pos, pc.text, pc.reading, pc.genuine_text};
        NeuralSelectStatus sst = NeuralSelectStatus::kUnavailable;
        engine.SelectNeuralCandidate(seed_s, 1, sid, &sst);
        bool has = false; uint64_t tok = 0;
        engine.TakeCommit(seed_s, &has, nullptr, &tok);
        break;
      }
    }
    engine.ClearComposition(seed_s);
    engine.DestroySession(seed_s);

    c.Check(reset_doc("gongshi"), "fresh TSF reset after seeding forget target");
    NeuralPool poolf; engine.EnumerateNeuralPool(session, &poolf);
    int pos = -1, lc_b = -1;
    for (size_t i = 0; i < poolf.pool.size(); ++i) {
      if (poolf.pool[i].text == w_forget_text) { pos = static_cast<int>(i); lc_b = poolf.pool[i].learned_count; break; }
    }
    if (pos >= 0 && poolf.pool.size() >= 2) {
      const PoolCandidate target_f = poolf.pool[static_cast<size_t>(pos)];
      std::vector<size_t> ord;
      for (size_t i = 0; i < poolf.pool.size(); ++i) ord.push_back(i);
      std::vector<size_t> ord_swapped;
      ord_swapped.push_back(static_cast<size_t>(pos));
      for (size_t i = 0; i < poolf.pool.size(); ++i) if (i != static_cast<size_t>(pos)) ord_swapped.push_back(i);
      std::vector<NeuralViewItem> vitems;
      for (size_t idx : ord_swapped) {
        const PoolCandidate& pc = poolf.pool[idx];
        NeuralViewItem vi;
        vi.id = {poolf.version, pc.abs_index, pc.end_pos, pc.text, pc.reading, pc.genuine_text};
        vitems.push_back(vi);
      }
      RimeEngine::Snapshot sn; engine.GetContext(session, &sn);
      s->neural_view_.BeginRequest(9002, poolf.version, s->generation_, s->neural_input_epoch_,
                                   s->neural_context_epoch_, sn.page_no, 0);
      s->neural_view_.Complete(9002, poolf.version, s->neural_context_epoch_, sn.version,
                               s->generation_, s->neural_input_epoch_, sn.page_no, 0, vitems, nullptr, false);
      s->neural_job_id_ = 0;
      s->RedrawNeuralCandidateWindow();
      const bool forgot = s->ForgetNeuralSlot(0, s->candidate_version_);
      NeuralPool pool_after; engine.EnumerateNeuralPool(session, &pool_after);
      int lc_a = -1;
      for (const auto& pc : pool_after.pool) if (pc.text == w_forget_text) lc_a = pc.learned_count;
      std::printf("NEURAL_FORGET_CHECK before=%d after=%d ok=%d\n", lc_b, lc_a, forgot ? 1 : 0);
      c.Check(lc_b >= 0 && forgot && lc_a < lc_b, "forget on reranked view removes bound native word contribution");
      (void)ord; (void)target_f;
    } else {
      c.Check(false, "find forget candidate in fresh pool after seed");
    }
  }

  // 4b) F-01: forget on suggestion row index native_display_count_ never touches hidden view[dn].
  {
    NeuralPool fp;
    s->CancelComposition(); engine.ClearComposition(session);
    for (const char ch : std::string("gongshi")) engine.ProcessKey(session, static_cast<int>(ch), 0);
    engine.EnumerateNeuralPool(session, &fp);
    RimeEngine::Snapshot fsn; engine.GetContext(session, &fsn);
    c.Check(fp.pool.size() > fsn.candidates.size() && fsn.candidates.size() >= 5,
            "pool has hidden items beyond native_display_count_ for F-01 test");
    const size_t dn = fsn.candidates.size();
    // Use items already learned from earlier clicks (pool items with learned_count>=0 and abs_index!=0),
    // else pool items that are not native leader; assert both have positive learned count via seed loop.
    auto in_watch_text = [&](const std::string& tx) {
      for (const auto& w : watch_items) if (w.text == tx) return true;
      return false;
    };
    std::string cand_hid = fp.pool[dn].text;
    std::string cand_sug;
    for (const auto& pc : fp.pool)
      if (pc.abs_index != 0 && !in_watch_text(pc.text) && pc.text != cand_hid && cand_sug.empty()) cand_sug = pc.text;
    c.Check(!cand_sug.empty() && cand_hid != cand_sug, "suggestion target and pinned hidden view[dn] target chosen");
    auto seed_one = [&](const std::string& txt) {
      const uintptr_t ls = engine.CreateSession();
      for (const char ch : std::string("gongshi")) engine.ProcessKey(ls, static_cast<int>(ch), 0);
      NeuralPool lp; engine.EnumerateNeuralPool(ls, &lp);
      for (const auto& pc : lp.pool) {
        if (pc.text == txt) {
          NativeCandidateIdentity id{lp.version, pc.abs_index, pc.end_pos, pc.text, pc.reading, pc.genuine_text};
          NeuralSelectStatus sst = NeuralSelectStatus::kUnavailable;
          engine.SelectNeuralCandidate(ls, 1, id, &sst);
          bool has = false; uint64_t tok = 0;
          engine.TakeCommit(ls, &has, nullptr, &tok);
          break;
        }
      }
      engine.ClearComposition(ls);
      engine.DestroySession(ls);
    };
    auto lookup_lc = [&](const std::string& txt) -> int {
      NeuralPool lp; engine.EnumerateNeuralPool(session, &lp);
      for (const auto& pc : lp.pool) if (pc.text == txt) return pc.learned_count;
      return -1;
    };
    seed_one(cand_sug);
    seed_one(cand_hid);

    auto build_full_view_with_sug = [&](bool pred_sug) {
      c.Check(reset_doc("gongshi"), "reset inside F-01 view build");
      NeuralPool vp; engine.EnumerateNeuralPool(session, &vp);
      RimeEngine::Snapshot vsn; engine.GetContext(session, &vsn);
      std::vector<NeuralViewItem> vitems;
      int hpos = -1;
      for (size_t i = 0; i < vp.pool.size(); ++i) {
        NeuralViewItem vi;
        vi.id = {vp.version, vp.pool[i].abs_index, vp.pool[i].end_pos, vp.pool[i].text, vp.pool[i].reading, vp.pool[i].genuine_text};
        vitems.push_back(vi);
        if (vp.pool[i].text == cand_hid) hpos = static_cast<int>(i);
      }
      if (hpos >= 0 && dn < vitems.size()) std::swap(vitems[dn], vitems[static_cast<size_t>(hpos)]);
      s->neural_view_.BeginRequest(9010, vp.version, s->generation_, s->neural_input_epoch_,
                                   s->neural_context_epoch_, vsn.page_no, 0);
      s->neural_view_.Complete(9010, vp.version, s->neural_context_epoch_, vsn.version,
                               s->generation_, s->neural_input_epoch_, vsn.page_no, 0, vitems, nullptr, false);
      int si = 0;
      for (size_t i = 0; i < vp.pool.size(); ++i) if (vp.pool[i].text == cand_sug) si = static_cast<int>(i);
      NeuralViewItem sitem;
      sitem.id = {vp.version, vp.pool[si].abs_index, vp.pool[si].end_pos, vp.pool[si].text, vp.pool[si].reading, vp.pool[si].genuine_text};
      sitem.is_prediction = pred_sug;
      s->neural_view_.SetSuggestionSlot(sitem, vp.version);
      s->neural_sug_item_ = sitem;
      s->neural_has_sug_ = true;
      s->neural_sug_is_prediction_ = pred_sug;
      s->RedrawNeuralCandidateWindow();
    };

    build_full_view_with_sug(false);
    const auto* pinned_vi = s->neural_view_.MapSlot(dn, s->candidate_version_, s->generation_);
    c.Check(s->native_display_count_ == dn && s->candidate_count_ == dn + 1 &&
                pinned_vi && pinned_vi->id.text == cand_hid,
            "suggestion row at native_display_count_ and view slot dn pinned to hidden candidate");
    const int s_b = lookup_lc(cand_sug), h_b = lookup_lc(cand_hid);
    const bool ok_f = s->ForgetNeuralSlot(static_cast<int>(s->native_display_count_), s->candidate_version_);
    const int s_a = lookup_lc(cand_sug), h_a = lookup_lc(cand_hid);
    std::printf("NEURAL_FORGET_SUG_ROW sug=%d->%d hidden=%d->%d ok=%d\n", s_b, s_a, h_b, h_a, ok_f ? 1 : 0);
    c.Check(ok_f && s_b >= 0 && s_a < s_b && h_b >= 0 && h_a == h_b,
            "forget on suggestion row decrements only suggestion target and never view[dn] target");

    build_full_view_with_sug(true);
    const int ph_b = lookup_lc(cand_sug), hh_b = lookup_lc(cand_hid);
    const bool ok_pf = s->ForgetNeuralSlot(static_cast<int>(s->native_display_count_), s->candidate_version_);
    const int ph_a = lookup_lc(cand_sug), hh_a = lookup_lc(cand_hid);
    c.Check(!ok_pf && ph_a == ph_b && hh_a == hh_b,
            "forget on prediction suggestion row refuses without touching pool items");
    s->neural_has_sug_ = false;
    s->neural_view_.ClearSuggestionSlot();
  }

  // 5) Failed host write compensation + clean retry (disk learning counts checked after owner shutdown).
  {
    NeuralPool wf;
    c.Check(setup_view_order("gongshi", 0, {i_fail, 1, 2}, &wf), "view built for failed host compensation");
    const PoolCandidate pc_fail = wf.pool[i_fail];
    add_watch(pc_fail, 0);
    const std::wstring before_doc = doc.text;
    doc.reject_write = true;
    s->SelectCandidate(0, s->candidate_version_);
    doc.reject_write = false;
    c.Check(doc.text == before_doc && !s->neural_view_.active(),
            "host write rejection leaves body unchanged and view invalidated");
    (void)before_doc;

    NeuralPool wr;
    c.Check(setup_view_order("gongshi", 0, {i_retry, 1, 2}, &wr), "view built for clean retry target");
    add_watch(wr.pool[i_retry], 1);
    const std::string retry_target = wr.pool[i_retry].text;
    doc.text.clear();
    s->SelectCandidate(0, s->candidate_version_);
    c.Check(doc.text == Utf8Local(retry_target) && s->composition_ == nullptr,
            "clean view click after failed write commits exact retry native word once");
  }

  // 6) Cross-page global abs_index (>= page_size) and low abs_index on page_no > 0.
  {
    NeuralPool cp;
    c.Check(reset_doc("gongshi"), "reset for cross-page selection test");
    s->engine_.EnumerateNeuralPool(session, &cp);
    int cpi = -1;
    for (size_t i = 0; i < cp.pool.size(); ++i) {
      if (cp.pool[i].abs_index < cp.page_size || cp.pool[i].end_pos != cp.input_len) continue;
      bool in_watch = false;
      for (const auto& w : watch_items) if (w.text == cp.pool[i].text) in_watch = true;
      if (!in_watch) { cpi = static_cast<int>(i); break; }
    }
    c.Check(cpi >= 0, "non-watch cross-page pool item with abs_index >= page_size found");
    if (cpi >= 0) {
      const PoolCandidate ch = cp.pool[cpi];
      // Use setup-independent direct identity view for cross-page candidate.
      c.Check(reset_doc("gongshi"), "cross-page tsf composition rebuild");
      RimeEngine::Snapshot csn; engine.GetContext(session, &csn);
      NeuralPool cpv; engine.EnumerateNeuralPool(session, &cpv);
      const PoolCandidate target_cp = cp.pool[cpi];
      std::vector<NeuralViewItem> cvi(1);
      cvi[0].id = {cpv.version, target_cp.abs_index, target_cp.end_pos, target_cp.text, target_cp.reading, target_cp.genuine_text};
      for (size_t i = 0; i < cpv.pool.size() && cvi.size() < 5; ++i) {
        if (cpv.pool[i].abs_index == target_cp.abs_index) continue;
        NeuralViewItem vi;
        vi.id = {cpv.version, cpv.pool[i].abs_index, cpv.pool[i].end_pos, cpv.pool[i].text, cpv.pool[i].reading, cpv.pool[i].genuine_text};
        cvi.push_back(vi);
      }
      s->neural_view_.BeginRequest(9020, cpv.version, s->generation_, s->neural_input_epoch_,
                                   s->neural_context_epoch_, csn.page_no, 0);
      s->neural_view_.Complete(9020, cpv.version, s->neural_context_epoch_, csn.version,
                               s->generation_, s->neural_input_epoch_, csn.page_no, 0, cvi, nullptr, false);
      s->RedrawNeuralCandidateWindow();
      s->SelectCandidate(0, s->candidate_version_);
      c.Check(doc.text == Utf8Local(target_cp.text) && s->composition_ == nullptr,
              "cross-page view slot 0 with abs_index >= page_size commits exact native text");
    }
    engine.ClearComposition(session);
    for (const char ch : std::string("gongshi")) engine.ProcessKey(session, static_cast<int>(ch), 0);
    engine.ProcessKey(session, 0xff56, 0);
    RimeEngine::Snapshot p2s; engine.GetContext(session, &p2s);
    NeuralPool cp2; engine.EnumerateNeuralPool(session, &cp2);
    int low_pi = -1;
    for (size_t i = 0; i < cp2.pool.size(); ++i) {
      if (cp2.pool[i].abs_index < 0 || cp2.pool[i].abs_index >= cp2.page_size) continue;
      bool in_w = false;
      for (const auto& w : watch_items) if (w.text == cp2.pool[i].text) in_w = true;
      if (!in_w) { low_pi = static_cast<int>(i); break; }
    }
    c.Check(p2s.page_no > 0 && cp2.page_no > 0 && low_pi >= 0,
            "session on page_no > 0 with non-leader low abs_index item available");
    if (low_pi >= 0) {
      const PoolCandidate low = cp2.pool[low_pi];
      NativeCandidateIdentity lid{cp2.version, low.abs_index, low.end_pos, low.text, low.reading, low.genuine_text};
      NeuralSelectStatus lst = NeuralSelectStatus::kUnavailable;
      engine.SelectNeuralCandidate(session, 1, lid, &lst);
      bool lhas = false; uint64_t ltok = 0;
      std::string lcommit = engine.TakeCommit(session, &lhas, nullptr, &ltok);
      c.Check(lst == NeuralSelectStatus::kSelected && lhas && lcommit == low.text,
              "selecting non-leader low abs_index on page_no>0 commits exact menu item once");
      engine.ClearComposition(session);
    }
    s->CancelComposition();
  }
  }

  if (!use_ext_owner) {
    engine.ShutdownOwner(&err);
    c.Check(WaitTestOwnerExit(instance), "neural identity owner exited cleanly");
  }

  if (!use_ext_owner) {
    const std::string base_profile = AiFixtureCloneProfile("nridb");
    ScopeExit cleanup_base_p{[&] { AiFixtureRemoveTree(base_profile); }};
    std::vector<int> before_lc(watch_items.size(), -999), after_lc(watch_items.size(), -999);
    {
      RimeEngine lb;
      lb.SetPaths(AiFixtureResourcesDir(), base_profile);
      std::string lerr;
      if (lb.EnsureReady(&lerr)) {
        const uintptr_t ls = lb.CreateSession();
        for (size_t i = 0; i < watch_items.size(); ++i)
          before_lc[i] = lb.LearnedCommitCount(ls, watch_items[i].reading, watch_items[i].genuine_text);
        lb.DestroySession(ls);
        lb.Shutdown();
      }
    }
    {
      RimeEngine la;
      la.SetPaths(AiFixtureResourcesDir(), profile);
      std::string lerr;
      if (la.EnsureReady(&lerr)) {
        const uintptr_t ls = la.CreateSession();
        for (size_t i = 0; i < watch_items.size(); ++i)
          after_lc[i] = la.LearnedCommitCount(ls, watch_items[i].reading, watch_items[i].genuine_text);
        la.DestroySession(ls);
        la.Shutdown();
      }
    }
    int bad_watch = 0, unchanged_checked = 0, once_checked = 0;
    for (size_t i = 0; i < watch_items.size(); ++i) {
      const int b = before_lc[i], a = after_lc[i];
      const bool ok = (watch_kind[i] == 0) ? (a == b && b != -999)
                                            : ((b < 0 && a == 1) || (b >= 0 && a == b + 1));
      if (watch_kind[i] == 0 && b != -999) ++unchanged_checked;
      if (watch_kind[i] == 1) ++once_checked;
      if (!ok) { ++bad_watch; std::printf("WATCH_DISK_FAIL wi=%zu kind=%d b=%d a=%d\n", i, watch_kind[i], b, a); }
    }
    const size_t ic_idx = 0;
    if (!watch_items.empty()) {
      std::printf("NEURAL_LEARN_CHECK click disk_before=%d disk_after=%d\n", before_lc[ic_idx], after_lc[ic_idx]);
    }
    c.Check(bad_watch == 0 && once_checked == 2 && unchanged_checked == 3,
            "disk-level userdb counts: failed-write and 2 unchosen neighbors unchanged, click and retry each learned exactly once");
  }
  const uint64_t total_ms = NowMs() - t_start;
  std::printf("NEURAL_FIXTURE_METRIC name=neural_rank_identity total_ms=%llu checks=%d failures=%d\n",
              static_cast<unsigned long long>(total_ms), *checks, c.failures);
  c.Check(total_ms < 10000, "neural_rank_identity within 10s budget");
  return c.failures;
}

int TestNeuralRankStaleFixture(int* checks) {
  using namespace autoime;
  Checker c{checks, 0};
  const uint64_t t_start = NowMs();
  const std::wstring wmodel = WideEnv(L"AUTOIME_TEST_NEURAL_MODEL");
  const std::wstring wort = WideEnv(L"AUTOIME_TEST_NEURAL_ORT_LIB");
  EnvVarGuard nman(L"AUTOIME_NEURAL_MANIFEST");
  nman.Set(Utf8Local(AiFixtureResourcesDir() + "\\neural-model.json").c_str());

  {
    OldOwnerPipeProbe probe;
    c.Check(probe.Start(GetCurrentProcessId()), "old owner pipe created for neural protocol test");
    EngineClient client;
    std::string err;
    const bool connected = client.Connect(&err, 1000, probe.pipe_name);
    c.Check(connected && client.Hello(&err), "client hello against non-neural owner");
    bool ok = false, match = false, supported = false;
    client.NeuralContext(99, 0, "ctx", &ok, &err);
    c.Check(!ok, "NeuralContext without capability returns ok=false");
    NeuralPool np;
    client.ReadNeuralPool(99, &np, &err);
    c.Check(np.status == NeuralPoolStatus::kUnsupported, "ReadNeuralPool maps kUnsupported locally");
    NativeCandidateIdentity id{123, 0, 2, "公式", "gong shi", "公式"};
    NeuralSelectStatus ss = NeuralSelectStatus::kUnavailable;
    client.NeuralSelect(99, 1, id, &ss, &err);
    c.Check(ss == NeuralSelectStatus::kUnsupported, "NeuralSelect maps kUnsupported locally");
    client.NeuralPinyinMatch(99, "gongshi", "公式", &match, &supported, &err);
    c.Check(!supported, "NeuralPinyinMatch without capability not supported");
    NeuralRerankStatus rs = NeuralRerankStatus::kReady;
    uint64_t jid = 99;
    client.NeuralRerankRequest(99, 123, 1, &rs, &jid, &err);
    c.Check(rs == NeuralRerankStatus::kUnsupported && jid == 0, "NeuralRerankRequest maps kUnsupported locally");
    NeuralJobResult jr;
    client.NeuralRerankPoll(99, 1, 123, &jr, &err);
    c.Check(jr.status == NeuralRerankStatus::kUnsupported, "NeuralRerankPoll maps kUnsupported locally");
    client.Close();
    probe.Finish();
    c.Check(probe.hello_seen && !probe.second_frame_seen,
            "zero new neural IPC bytes sent to owner lacking capability");
  }

  // Corrupt model manifest verification classification locally.
  {
    const std::string scratch = ScratchDir("ncorrupt");
    ScopeExit cleanup_scratch{[&] { RemoveDirRecursive(scratch); }};
    const std::string bad = scratch + "\\bad.ort";
    { HANDLE h = CreateFileA(bad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      const char data[] = "not-a-valid-neural-model";
      DWORD wr = 0; WriteFile(h, data, sizeof(data) - 1, &wr, nullptr); CloseHandle(h); }
    NeuralModelSpec spec;
    std::string detail;
    c.Check(InspectNeuralModel(AiFixtureResourcesDir() + "\\neural-model.json", bad, &spec, &detail) ==
                NeuralModelInspect::kCorrupt, "corrupt model bytes classified kCorrupt");
    c.Check(InspectNeuralModel(AiFixtureResourcesDir() + "\\neural-model.json",
                               scratch + "\\missing.ort", &spec, &detail) == NeuralModelInspect::kMissing,
            "missing model file classified kMissing");
  }

  EnvVarGuard ne(L"AUTOIME_NEURAL_ENABLE"); ne.Set(L"1");
  EnvVarGuard nm(L"AUTOIME_NEURAL_MODEL"); nm.Set(wmodel);
  EnvVarGuard no(L"AUTOIME_NEURAL_ORT_LIB"); no.Set(wort);
  EnvVarGuard nt(L"AUTOIME_NEURAL_TIMEOUT_MS"); nt.Set(L"50");

  const char* ext_prof = std::getenv("AUTOIME_TEST_NEURAL_PROFILE");
  const char* ext_inst = std::getenv("AUTOIME_TEST_NEURAL_INSTANCE");
  const bool use_ext_owner = ext_prof && *ext_prof && ext_inst && *ext_inst;
  const std::string profile = use_ext_owner ? std::string(ext_prof) : AiFixtureCloneProfile("nrs");
  ScopeExit cleanup_profile{[&] { if (!use_ext_owner) AiFixtureRemoveTree(profile); }};
  HWND host = CreateForegroundHostWindow();
  ScopeExit close_host{[&] { if (host) DestroyWindow(host); PumpMessages(); }};

  FakeDoc doc(L"");
  ThreadMgrObj tm(&doc);
  CTextService* s = AiTestAccess::New(&tm, true);
  ScopeExit cleanup_service{[&] { AiTestAccess::Destroy(s); }};
  ITfContext* ctx = static_cast<ITfContext*>(&doc);
  s->neural_enabled_override_ = 1;

  RimeEngine& engine = s->engine_;
  const std::string instance = use_ext_owner ? std::string(ext_inst) : ("nrs-" + std::to_string(GetCurrentProcessId()));
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  engine.SetRemoteInstance(instance);
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  std::string err;
  const uint64_t t_er1 = NowMs();
  c.Check(engine.EnsureReady(&err), "neural stale shared owner ready");
  std::printf("NEURAL_STALE_PREP owner_ready_ms=%llu maintenance=%d\n", static_cast<unsigned long long>(NowMs() - t_er1), engine.LastMaintenance());
  c.Check(AiTestAccess::CreateSession(s) != 0, "neural stale session created");
  const uintptr_t session = AiTestAccess::Session(s);

  auto reset_doc = [&](const char* keys) {
    s->CancelComposition();
    engine.ClearComposition(session);
    doc.text.clear();
    doc.sel_start = doc.sel_end = 0;
    s->engine_composing_ = false;
    s->neural_enabled_override_ = 1;
    s->neural_supported_ = true;
    return keys == nullptr || TypeAsciiThroughService(s, ctx, keys);
  };
  auto force_swap_view = [&](int req_id) -> bool {
    NeuralPool pool;
    if (!s->engine_.EnumerateNeuralPool(session, &pool) || pool.pool.size() < 3) return false;
    RimeEngine::Snapshot sn;
    engine.GetContext(session, &sn);
    std::vector<NeuralViewItem> vitems;
    for (size_t i = 0; i < pool.pool.size(); ++i) {
      const size_t pick = (i == 0) ? 2 : (i == 2 ? 0 : i);
      const PoolCandidate& pc = pool.pool[pick];
      NeuralViewItem vi;
      vi.id = {pool.version, pc.abs_index, pc.end_pos, pc.text, pc.reading, pc.genuine_text};
      vitems.push_back(vi);
    }
    s->neural_view_.BeginRequest(static_cast<uint64_t>(req_id), pool.version, s->generation_,
                                 s->neural_input_epoch_, s->neural_context_epoch_, sn.page_no, 0);
    const ViewApplyResult r = s->neural_view_.Complete(
        static_cast<uint64_t>(req_id), pool.version, s->neural_context_epoch_, sn.version,
        s->generation_, s->neural_input_epoch_, sn.page_no, 0, vitems, nullptr, false);
    s->neural_job_id_ = 0;
    s->neural_req_version_ = 0;
    s->RedrawNeuralCandidateWindow();
    return r == ViewApplyResult::kAppliedView;
  };

  std::printf("STALE_T pre_A ms=%llu\n", static_cast<unsigned long long>(NowMs() - t_start));
  // A) Typing next key invalidates view immediately; direct stale ApplySelectedCandidate refuses.
  c.Check(reset_doc("gongshi") && force_swap_view(101), "stale setup view active");
  c.Check(TypeAsciiThroughService(s, ctx, "x"), "type one more letter x");
  c.Check(!s->neural_view_.active(), "typing new letter invalidates reranked view");
  {
    RimeEngine::Snapshot sn;
    engine.GetContext(session, &sn);
    const std::wstring doc_before = doc.text;
    const uint64_t oldver = sn.version > 1 ? sn.version - 1 : 0;
    s->ApplySelectedCandidate(0, oldver);
    c.Check(doc.text == doc_before, "stale version ApplySelectedCandidate commits nothing");
  }

  std::printf("STALE_T A_done ms=%llu\n", static_cast<unsigned long long>(NowMs() - t_start));
  // B) Page switch and F2 invalidate view.
  c.Check(reset_doc("gongshi") && force_swap_view(102), "page switch setup view active");
  s->ProcessKey(0xff56, 0);
  c.Check(!s->neural_view_.active(), "Page_Down invalidates reranked view");
  RimeEngine::Snapshot pg;
  engine.GetContext(session, &pg);
  c.Check(pg.page_no >= 1, "Page_Down advanced native page without rerank interference");

  c.Check(reset_doc("gongshi") && force_swap_view(103), "F2 setup view active");
  RimeEngine::Snapshot f2sn;
  engine.GetContext(session, &f2sn);
  s->ToggleSegmentAt(f2sn.version);
  c.Check(!s->neural_view_.active(), "F2 toggle segment invalidates reranked view");

  std::printf("STALE_T B_done ms=%llu\n", static_cast<unsigned long long>(NowMs() - t_start));
  // C) Focus loss and document focus switch clear context and view.
  c.Check(reset_doc("gongshi") && force_swap_view(104), "focus loss setup view active");
  engine.NeuralSetContext(session, false, "计算面积要用");
  s->neural_context_live_ = true;
  s->neural_context_chars_ = 6;
  const uint64_t gen_before = s->generation_;
  s->OnSetFocus(FALSE);
  c.Check(!s->neural_view_.active() && !s->neural_has_sug_ && s->generation_ > gen_before &&
              s->neural_context_chars_ == 0 && !s->neural_context_live_,
          "focus loss invalidates view and clears session context state");
  s->OnSetFocus(TRUE);
  c.Check(reset_doc("gongshi") && force_swap_view(105), "doc focus switch setup view active");
  engine.NeuralSetContext(session, false, "前文上下文");
  s->neural_context_live_ = true;
  s->neural_context_chars_ = 5;
  s->OnSetFocus(static_cast<ITfDocumentMgr*>(nullptr), static_cast<ITfDocumentMgr*>(nullptr));
  c.Check(!s->neural_view_.active() && !s->neural_context_live_ && s->neural_context_chars_ == 0,
          "document focus switch clears neural context and view");

  std::printf("STALE_T C_done ms=%llu\n", static_cast<unsigned long long>(NowMs() - t_start));
  // D) Cross-application / cross-service session isolation on same owner process.
  {
    FakeDoc doc2(L"");
    ThreadMgrObj tm2(&doc2);
    CTextService* s2 = AiTestAccess::New(&tm2, true);
    ScopeExit cleanup_s2{[&] { AiTestAccess::Destroy(s2); }};
    s2->neural_enabled_override_ = 1;
    s2->engine_.SetModuleDir(AiFixtureExeDir());
    s2->engine_.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
    s2->engine_.SetRemote(true);
    s2->engine_.SetRemoteInstance(instance);
    s2->engine_.SetPaths(AiFixtureResourcesDir(), profile);
    std::string err2;
    c.Check(s2->engine_.EnsureReady(&err2) && AiTestAccess::CreateSession(s2) != 0,
            "second cross-app TSF client session on shared owner");
    c.Check(reset_doc("gongshi") && force_swap_view(106), "cross-app first view active");
    engine.NeuralSetContext(session, false, "拟录用名单正在");
    s->neural_context_live_ = true;
    s->neural_context_chars_ = 7;
    const std::wstring doc1_before = doc.text;
    s2->neural_input_epoch_ = 42;
    c.Check(TypeAsciiThroughService(s2, static_cast<ITfContext*>(&doc2), "nihao"),
            "second app types independent input");
    c.Check(!s2->neural_view_.active() && !s2->neural_has_sug_,
            "second app has no leaked neural view or suggestion");
    RimeEngine::Snapshot v2snap;
    const bool g2 = s2->engine_.GetContext(AiTestAccess::Session(s2), &v2snap);
    c.Check(g2 && v2snap.version != 0, "cross-app second session context readable");
    c.Check(doc.text == doc1_before, "cross-app second app typing did not change first app document");
    c.Check(s->neural_view_.active() && s->neural_context_chars_ == 7 && s->neural_context_live_,
            "first service keeps its own reranked view and neural context while second service types");
    c.Check(AiTestAccess::Session(s2) != session, "cross-app sessions have distinct session ids");
  }

  // E) Delayed out-of-order jobs superseded by newer job on same session key.
  {
    NeuralJobCenter jc;
    struct SlowScorer : public NeuralScorer {
      bool Score(const std::vector<std::string>& texts, const std::string&,
                 uint32_t, double* ms, std::vector<double>* out, std::string* code) override {
        Sleep(120);
        out->assign(texts.size(), 1.0);
        if (ms) *ms = 120.0;
        *code = "ok";
        return true;
      }
    };
    jc.SetScorerFactoryForTests([](std::string*) {
      return std::unique_ptr<NeuralScorer>(new SlowScorer());
    });
    c.Check(reset_doc("gongshi"), "reset for job supersede test");
    NeuralPool pool;
    s->engine_.EnumerateNeuralPool(session, &pool);
    c.Check(pool.status == NeuralPoolStatus::kOk && pool.rerankable(), "job supersede pool rerankable");
    const uint64_t j1 = jc.Submit(77, 1, pool, "");
    const uint64_t j2 = jc.Submit(77, 2, pool, "");
    NeuralJobResult r1, r2;
    r2.status = NeuralRerankStatus::kPending;
    const uint64_t dl = NowMs() + 3000;
    while (NowMs() < dl && r2.status == NeuralRerankStatus::kPending) {
      jc.Poll(j1, &r1);
      jc.Poll(j2, &r2);
      Sleep(10);
    }
    c.Check(r1.status == NeuralRerankStatus::kStale && r2.status == NeuralRerankStatus::kReady,
            "superseded job returns stale and never applies late order");
    jc.Shutdown();
    c.Check(jc.ActiveWorkerCount() == 0, "job center workers drained to zero");
  }

  std::printf("STALE_T E_done ms=%llu\n", static_cast<unsigned long long>(NowMs() - t_start));
  std::string pred_check_text, pred_check_keys;
  // G) Prediction: wrong pinyin / duplicate / short pause rejected keeping page; valid new prediction
  //    sits in independent suggestion slot, explicit F6 adopts once with no Rime user learning.
  {
    c.Check(reset_doc("gongshi"), "prediction reset gongshi");
    engine.NeuralSetContext(session, false, "拟录用名单正在");
    s->neural_context_live_ = true;
    s->neural_context_chars_ = 7;
    RimeEngine::Snapshot sn;
    engine.GetContext(session, &sn);
    uint64_t ver = sn.version;
    std::vector<std::wstring> page_before = sn.candidates;
    c.Check(!s->OfferNeuralPrediction("拟公示名单", ver, 500) && s->candidate_version_ == ver,
            "pinyin-mismatched prediction rejected and original version kept");
    engine.GetContext(session, &sn);
    c.Check(sn.candidates == page_before && sn.version == ver, "pinyin mismatch keeps original page intact");
    c.Check(!s->OfferNeuralPrediction("公式", ver, 500), "pool duplicate prediction rejected by dedup");
    { bool pm_probe = false; const bool pm_ok = engine.VerifyNeuralPredictionPinyin(session, "gongshi", "公式", &pm_probe);
      std::printf("PM_CALL ok=%d m=%d\n", pm_ok ? 1 : 0, pm_probe ? 1 : 0);
      c.Check(pm_ok && pm_probe, "pinyin_match native query gongshi -> 公式 true on Windows"); }

    std::string new_pred, pred_keys, pred_code;
    const char* cand_inputs[][2] = {{"shishi", "shishi"}, {"jishi", "jishi"}, {"xishi", "xishi"}, {"gongshi", "gongshi"}};
    for (const auto& pair : cand_inputs) {
      if (!reset_doc(pair[0])) continue;
      std::string key = pair[0], code = pair[1];
      NeuralPool gp;
      s->engine_.EnumerateNeuralPool(session, &gp);
      std::vector<std::string> pool_texts;
      for (const auto& pc : gp.pool) pool_texts.push_back(pc.text);
      std::vector<std::string> candidates_scanned;
      for (int page = 0; page < 30; ++page) {
        RimeEngine::Snapshot psnap;
        engine.GetContext(session, &psnap);
        for (const auto& w : psnap.candidates) {
          const std::string t = WideToUtf8Local(w);
          if (std::find(pool_texts.begin(), pool_texts.end(), t) != pool_texts.end()) continue;
          if (autoime::NeuralUtf8CharCount(t) < 2) continue;
          candidates_scanned.push_back(t);
        }
        if (psnap.is_last_page) break;
        if (!engine.ProcessKey(session, 0xff56, 0)) break;
      }
      for (const auto& t : candidates_scanned) {
        bool pm = false;
        if (engine.VerifyNeuralPredictionPinyin(session, code, t, &pm) && pm) {
          new_pred = t; pred_keys = key; pred_code = code;
          break;
        }
      }
      if (!new_pred.empty()) break;
    }
    // Restore clean page-1 composition for chosen input and append context.
    c.Check(!pred_keys.empty() && reset_doc(pred_keys.c_str()), "prediction fresh reset after scan");
    engine.NeuralSetContext(session, false, "拟录用名单正在");
    s->neural_context_live_ = true;
    s->neural_context_chars_ = 7;
    engine.GetContext(session, &sn);
    ver = sn.version;
    page_before = sn.candidates;
    // Wrong-pinyin and duplicate checks on this chosen input:
    c.Check(!s->OfferNeuralPrediction("拟公示名单", ver, 500), "mismatched prediction on pred input rejected");
    c.Check(!s->OfferNeuralPrediction(new_pred, ver, 100), "prediction below pause threshold rejected");
    c.Check(!new_pred.empty(), "found exact-pinyin non-pool candidate text for prediction test");
    if (!new_pred.empty()) {
      c.Check(!s->OfferNeuralPrediction(new_pred, ver, 100), "prediction below pause threshold rejected");
      c.Check(!autoime::PredictionEligible(true, true, false, 100, std::string("x"), pred_code, true, true) &&
                  autoime::PredictionEligible(true, true, false, 450, std::string("x"), pred_code, true, true),
              "pure pause gate rejects 100ms and accepts 450ms (non-vacuous pause test)");
      {
        RimeEngine::Snapshot ds; engine.GetContext(session, &ds);
        NeuralPool dp; engine.EnumerateNeuralPool(session, &dp);
        std::string dc;
        for (unsigned char ch : ds.preedit_utf8) { if (ch >= 'a' && ch <= 'z') dc.push_back(static_cast<char>(ch)); }
        bool dpm = false; engine.VerifyNeuralPredictionPinyin(session, dc, new_pred, &dpm);
        std::printf("PRED_OFFER_DIAG ver_match=%d cv_eq=%d gen_eq=%d pool_st=%d pool_ver_eq=%d pm=%d dup=%d clean=%d has_sug=%d active_view=%d\n",
                    ds.version == ver ? 1 : 0, s->candidate_version_ == ver ? 1 : 0,
                    s->candidate_generation_ == s->generation_ ? 1 : 0,
                    static_cast<int>(dp.status), dp.version == ver ? 1 : 0, dpm ? 1 : 0,
                    autoime::IsPredictionDuplicate(new_pred, new_pred, dp) ? 1 : 0,
                    autoime::IsCleanPredictionText(new_pred, 2) ? 1 : 0,
                    s->neural_has_sug_ ? 1 : 0, s->neural_view_.active() ? 1 : 0, s->neural_context_chars_);
      }
      c.Check(s->OfferNeuralPrediction(new_pred, ver, 450), "eligible pinyin-matching new prediction offered");
      c.Check(s->neural_has_sug_ && s->neural_sug_is_prediction_ && !s->neural_view_.active() &&
                  s->candidate_version_ == ver,
              "prediction in independent suggestion slot without changing native view or number keys");
      engine.GetContext(session, &sn);
      c.Check(sn.candidates == page_before && sn.version == ver, "prediction offer leaves native page untouched");

      // Stale version adopt refused.
      const std::wstring before_adopt_doc = doc.text;
      c.Check(!s->AdoptNeuralPrediction(new_pred, ver - 1) && doc.text == before_adopt_doc,
              "stale version prediction adopt refused");

      // Explicit F6 adopt once.
      BOOL eaten = FALSE;
      s->OnTestKeyDown(ctx, VK_F6, 0, &eaten);
      s->OnKeyDown(ctx, VK_F6, 0, &eaten);
      c.Check(doc.text == Utf8Local(new_pred) && s->composition_ == nullptr &&
                  !s->neural_has_sug_ && !s->neural_view_.active(),
              "F6 explicitly adopts prediction once and closes composition");

      // Repeat adoption on old version / F6 again must not write twice.
      const std::wstring doc_after_once = doc.text;
      c.Check(!s->AdoptNeuralPrediction(new_pred, ver) && doc.text == doc_after_once,
              "repeated prediction adopt on old version does not write again");

      pred_check_text = new_pred;
      pred_check_keys = pred_keys;
      s->OnTestKeyDown(ctx, VK_F6, 0, &eaten);
      s->OnKeyDown(ctx, VK_F6, 0, &eaten);
      c.Check(doc.text == doc_after_once, "second F6 without valid suggestion never writes twice");
    }

    // Lua pinyin_match enforces caller code and apostrophe raw byte _end.
    {
      const uintptr_t ps = engine.CreateSession();
      for (const char ch : std::string("gong'shi")) engine.ProcessKey(ps, static_cast<int>(ch), 0);
      bool pm_ok_a = false, pm_bad_code = false;
      const bool ok_a = engine.VerifyNeuralPredictionPinyin(ps, "gongshi", "公式", &pm_ok_a);
      const bool ok_b = engine.VerifyNeuralPredictionPinyin(ps, "shishi", "公式", &pm_bad_code);
      c.Check(ok_a && pm_ok_a, "pinyin_match true for apostrophe input gong'shi with compact code and exact pinyin");
      c.Check(ok_b && !pm_bad_code, "pinyin_match rejects mismatched pm_code shishi on input gong'shi");
      engine.DestroySession(ps);
    }

    // Prediction explicit adopt on host write failure: no write, no context growth, no repeat write.
    {
      c.Check(reset_doc(pred_keys.c_str()), "prediction host-reject fresh reset");
      engine.NeuralSetContext(session, false, "拟录用名单正在");
      s->neural_context_live_ = true;
      s->neural_context_chars_ = 7;
      RimeEngine::Snapshot prs; engine.GetContext(session, &prs);
      c.Check(s->OfferNeuralPrediction(new_pred, prs.version, 500), "prediction re-offered before host-reject test");
      const std::wstring doc_before_rej = doc.text;
      const int ctx_chars_before = s->neural_context_chars_;
      doc.reject_write = true;
      const bool rej_adopt = s->AdoptNeuralPrediction(new_pred, prs.version);
      doc.reject_write = false;
      c.Check(!rej_adopt && doc.text == doc_before_rej && !s->neural_has_sug_ &&
                  s->neural_context_chars_ <= ctx_chars_before,
              "host write failure on prediction adopt writes no body and appends no new context");
      BOOL peaten = FALSE;
      s->OnTestKeyDown(ctx, VK_F6, 0, &peaten);
      s->OnKeyDown(ctx, VK_F6, 0, &peaten);
      c.Check(doc.text == doc_before_rej, "F6 after failed prediction adopt never repeats a rejected write");
    }
  }

  if (!use_ext_owner) {
    engine.ShutdownOwner(&err);
    c.Check(WaitTestOwnerExit(instance), "neural stale owner exited cleanly");
  }
  if (!use_ext_owner && !pred_check_text.empty() && !pred_check_keys.empty()) {
    const std::string base_profile = AiFixtureCloneProfile("npbase");
    ScopeExit cleanup_base{[&] { AiFixtureRemoveTree(base_profile); }};
    int before_count = -999, after_count = -999;
    std::string pr_reading, pr_gtext;
    {
      RimeEngine loc_before;
      loc_before.SetPaths(AiFixtureResourcesDir(), base_profile);
      std::string lerr;
      if (loc_before.EnsureReady(&lerr)) {
        const uintptr_t ls = loc_before.CreateSession();
        for (const char ch : pred_check_keys) loc_before.ProcessKey(ls, static_cast<int>(ch), 0);
        NeuralPool lp;
        if (loc_before.EnumerateNeuralPool(ls, &lp)) {
          for (const auto& obs : lp.observed) {
            if (obs.text == pred_check_text) {
              pr_reading = obs.reading;
              pr_gtext = obs.genuine_text;
              break;
            }
          }
        }
        if (!pr_reading.empty()) {
          before_count = loc_before.LearnedCommitCount(ls, pr_reading, pr_gtext);
        }
        loc_before.DestroySession(ls);
        loc_before.Shutdown();
      }
    }
    {
      RimeEngine loc_after;
      loc_after.SetPaths(AiFixtureResourcesDir(), profile);
      std::string lerr;
      if (loc_after.EnsureReady(&lerr) && !pr_reading.empty()) {
        const uintptr_t ls = loc_after.CreateSession();
        after_count = loc_after.LearnedCommitCount(ls, pr_reading, pr_gtext);
        loc_after.DestroySession(ls);
        loc_after.Shutdown();
      }
    }
    std::printf("PRED_USERDB_LEARN before=%d after=%d found_meta=%d\n",
                before_count, after_count, pr_reading.empty() ? 0 : 1);
    c.Check(!pr_reading.empty() && after_count == before_count,
            "prediction F6 adopt wrote zero userdb learning count on disk after owner shutdown");
  }
  const uint64_t total_ms = NowMs() - t_start;
  std::printf("NEURAL_FIXTURE_METRIC name=neural_rank_stale total_ms=%llu checks=%d failures=%d\n",
              static_cast<unsigned long long>(total_ms), *checks, c.failures);
  c.Check(total_ms < 10000, "neural_rank_stale within 10s budget");
  return c.failures;
}

int RunNeuralOwnerFaultForScript(const std::string& kind) {
  using namespace autoime;
  int checks = 0, failures = 0;
  auto check = [&](bool ok, const char* label) {
    ++checks;
    if (!ok) { ++failures; std::printf("FAIL fault %s: %s\n", kind.c_str(), label); }
  };
  const uint64_t t0 = NowMs();
  const std::wstring wmodel = WideEnv(L"AUTOIME_TEST_NEURAL_MODEL");
  const std::wstring wort = WideEnv(L"AUTOIME_TEST_NEURAL_ORT_LIB");
  const std::wstring wmanifest = WideEnv(L"AUTOIME_NEURAL_MANIFEST");
  const std::string scratch = ScratchDir("nflt");
  ScopeExit cleanup_scratch{[&] { RemoveDirRecursive(scratch); }};
  std::wstring model_to_use = wmodel;
  EnvVarGuard ne(L"AUTOIME_NEURAL_ENABLE"); ne.Set(L"1");
  EnvVarGuard nm(L"AUTOIME_NEURAL_MODEL");
  EnvVarGuard no(L"AUTOIME_NEURAL_ORT_LIB"); no.Set(wort);
  EnvVarGuard nman(L"AUTOIME_NEURAL_MANIFEST"); nman.Set(wmanifest);
  EnvVarGuard nt(L"AUTOIME_NEURAL_TIMEOUT_MS");
  if (kind == "timeout") {
    model_to_use = wmodel;
    nt.Set(L"0");  // deterministic forced inference timeout on real ORT scorer
  } else {
    const std::string bad = scratch + "\\corrupt.ort";
    { HANDLE h = CreateFileA(bad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      std::string blob(2048, 'x'); DWORD wr = 0;
      WriteFile(h, blob.data(), static_cast<DWORD>(blob.size()), &wr, nullptr); CloseHandle(h); }
    model_to_use = Utf8Local(bad);
    nt.Set(L"50");
  }
  nm.Set(model_to_use);

  const std::string profile = AiFixtureCloneProfile(kind == "timeout" ? "nfto" : "nfco");
  ScopeExit cleanup_profile{[&] { AiFixtureRemoveTree(profile); }};
  const std::string instance = "nf" + kind + "-" + std::to_string(GetCurrentProcessId());
  RimeEngine engine;
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  engine.SetRemoteInstance(instance);
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  std::string err;
  check(engine.EnsureReady(&err), "fault owner EnsureReady");
  const uintptr_t session = engine.CreateSession();
  for (char ch : std::string("gongshi")) engine.ProcessKey(session, static_cast<int>(ch), 0);
  RimeEngine::Snapshot before, after;
  engine.GetContext(session, &before);
  NeuralRerankStatus rst = NeuralRerankStatus::kPending;
  uint64_t job_id = 0;
  const bool req_ok = engine.NeuralRerankRequest(session, before.version, 1, &rst, &job_id);
  if (kind == "timeout") {
    check(req_ok && rst == NeuralRerankStatus::kPending && job_id != 0, "timeout job accepted");
  } else {
    // Corrupt model rejected either synchronously at request (disabled/missing) or async poll.
  }
  NeuralJobResult pr;
  pr.status = NeuralRerankStatus::kPending;
  const uint64_t dl = NowMs() + 6000;
  while (NowMs() < dl && pr.status == NeuralRerankStatus::kPending && job_id != 0) {
    engine.NeuralRerankPoll(session, job_id, before.version, &pr);
    if (pr.status == NeuralRerankStatus::kPending) Sleep(10);
  }
  engine.GetContext(session, &after);
  const bool page_same = before.candidates == after.candidates && before.page_no == after.page_no &&
                         before.preedit_utf8 == after.preedit_utf8 && before.version == after.version;
  std::printf("NEURAL_OWNER_FAULT kind=%s req_status=%d poll_status=%d detail=%s page_unchanged=%d\n",
              kind.c_str(), static_cast<int>(rst), static_cast<int>(pr.status),
              pr.detail.c_str(), page_same ? 1 : 0);
  if (kind == "timeout") {
    check(pr.status == NeuralRerankStatus::kTimeout, "real owner job returns kTimeout");
  } else {
    check(pr.status == NeuralRerankStatus::kMissingOrCorrupt ||
          pr.status == NeuralRerankStatus::kDisabled,
          "corrupt model never passes as pending timeout and returns kMissingOrCorrupt/kDisabled");
  }
  check(page_same, "fault leaves native page and version unchanged");
  engine.DestroySession(session);
  engine.ShutdownOwner(&err);
  WaitTestOwnerExit(instance);
  const uint64_t wall_ms = NowMs() - t0;
  std::printf("NEURAL_FAULT_SUMMARY kind=%s wall_ms=%llu checks=%d failures=%d\n",
              kind.c_str(), static_cast<unsigned long long>(wall_ms), checks, failures);
  return failures == 0 ? 0 : 5;
}

int RunNeuralOwnerLatencyForScript() {
  using namespace autoime;
  int failures = 0;
  const uint64_t wall0 = NowMs();
  const std::wstring wmodel = WideEnv(L"AUTOIME_TEST_NEURAL_MODEL");
  const std::wstring wort = WideEnv(L"AUTOIME_TEST_NEURAL_ORT_LIB");
  EnvVarGuard nman(L"AUTOIME_NEURAL_MANIFEST");
  nman.Set(Utf8Local(AiFixtureResourcesDir() + "\\neural-model.json").c_str());
  EnvVarGuard ne(L"AUTOIME_NEURAL_ENABLE"); ne.Set(L"1");
  EnvVarGuard nm(L"AUTOIME_NEURAL_MODEL"); nm.Set(wmodel);
  EnvVarGuard no(L"AUTOIME_NEURAL_ORT_LIB"); no.Set(wort);
  EnvVarGuard nt(L"AUTOIME_NEURAL_TIMEOUT_MS"); nt.Set(L"50");
  auto steady_ms = []() -> double {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
  };
  auto pct = [](std::vector<double> v, double p) -> double {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const size_t idx = static_cast<size_t>((v.size() - 1) * p + 0.5);
    return v[idx > v.size() - 1 ? v.size() - 1 : idx];
  };

  const std::string profile = AiFixtureCloneProfile("nlat");
  ScopeExit cleanup_profile{[&] { AiFixtureRemoveTree(profile); }};
  const std::string instance = "nlat-" + std::to_string(GetCurrentProcessId());
  RimeEngine engine;
  engine.SetModuleDir(AiFixtureExeDir());
  engine.SetEngineExe(AiFixtureExeDir() + "\\autoime_engine.exe");
  engine.SetRemote(true);
  engine.SetRemoteInstance(instance);
  engine.SetPaths(AiFixtureResourcesDir(), profile);
  std::string err;
  if (!engine.EnsureReady(&err)) {
    std::printf("NEURAL_OWNER_LAT_ERROR stage=ensure_ready\n");
    return 5;
  }
  const char* ctxs[] = {"拟录用名单正在", "计算面积要用", "昨天开会讨论的是", "这份报告里的"};
  double cold_e2e = 0, cold_job = 0, cold_score = 0;
  NeuralRerankStatus cold_st = NeuralRerankStatus::kPending;
  {
    const uintptr_t sc = engine.CreateSession();
    engine.NeuralSetContext(sc, true, "");
    engine.NeuralSetContext(sc, false, "拟录用名单正在");
    engine.ClearComposition(sc);
    for (const char ch : std::string("gongshi")) engine.ProcessKey(sc, static_cast<int>(ch), 0);
    RimeEngine::Snapshot sn;
    engine.GetContext(sc, &sn);
    NeuralRerankStatus rst = NeuralRerankStatus::kPending;
    uint64_t job_id = 0;
    const double t0 = steady_ms();
    engine.NeuralRerankRequest(sc, sn.version, 1, &rst, &job_id);
    NeuralJobResult jr;
    jr.status = NeuralRerankStatus::kPending;
    while (jr.status == NeuralRerankStatus::kPending) {
      engine.NeuralRerankPoll(sc, job_id, sn.version, &jr);
      if (jr.status == NeuralRerankStatus::kPending) Sleep(5);
    }
    cold_e2e = steady_ms() - t0;
    cold_job = jr.job_ms;
    cold_score = jr.score_ms;
    cold_st = jr.status;
    engine.DestroySession(sc);
    engine.ShutdownOwner(&err);
    WaitTestOwnerExit(instance);
    if (!engine.EnsureReady(&err)) {
      std::printf("NEURAL_OWNER_LAT_ERROR stage=warm_restart\n");
      return 5;
    }
  }
  const uintptr_t session3 = engine.CreateSession();
  const auto type_s3 = [&]() -> uint64_t {
    engine.ClearComposition(session3);
    for (const char ch : std::string("gongshi")) engine.ProcessKey(session3, static_cast<int>(ch), 0);
    RimeEngine::Snapshot sn;
    engine.GetContext(session3, &sn);
    return sn.version;
  };
  for (int i = 0; i < 3; ++i) {
    engine.NeuralSetContext(session3, true, "");
    engine.NeuralSetContext(session3, false, ctxs[i % 4]);
    const uint64_t wver = type_s3();
    NeuralRerankStatus rst = NeuralRerankStatus::kPending; uint64_t jid = 0;
    engine.NeuralRerankRequest(session3, wver, 1, &rst, &jid);
    NeuralJobResult jr; jr.status = NeuralRerankStatus::kPending;
    while (jr.status == NeuralRerankStatus::kPending) {
      engine.NeuralRerankPoll(session3, jid, wver, &jr);
      if (jr.status == NeuralRerankStatus::kPending) Sleep(1);
    }
  }

  std::vector<double> e2e_v, job_v, score_v, ctx_v;
  int ready_count = 0, sug_count = 0, other_count = 0;
  for (int i = 0; i < 30; ++i) {
    const double c0 = steady_ms();
    const bool okc = engine.NeuralSetContext(session3, true, "") &&
                     engine.NeuralSetContext(session3, false, ctxs[i % 4]);
    ctx_v.push_back(steady_ms() - c0);
    if (!okc) ++failures;
    const uint64_t ver = type_s3();
    NeuralRerankStatus rst = NeuralRerankStatus::kPending;
    uint64_t job_id = 0;
    const double t0 = steady_ms();
    if (!engine.NeuralRerankRequest(session3, ver, 1, &rst, &job_id)) ++failures;
    NeuralJobResult jr;
    jr.status = NeuralRerankStatus::kPending;
    uint32_t polls = 0;
    while (jr.status == NeuralRerankStatus::kPending && polls < 2000) {
      engine.NeuralRerankPoll(session3, job_id, ver, &jr);
      if (jr.status == NeuralRerankStatus::kPending) Sleep(1);
      ++polls;
    }
    e2e_v.push_back(steady_ms() - t0);
    job_v.push_back(jr.job_ms);
    score_v.push_back(jr.score_ms);
    if (jr.status == NeuralRerankStatus::kReady) ++ready_count;
    else if (jr.status == NeuralRerankStatus::kSuggestionOnly) ++sug_count;
    else ++other_count;
  }

  // Context clear effectiveness: after clear, context on owner must not leak into next job.
  engine.NeuralSetContext(session3, true, "");
  engine.NeuralSetContext(session3, false, "拟录用名单正在");
  const bool ctx_clear_ok = engine.NeuralSetContext(session3, true, "");
  // Run one more job after clear to verify clean service continues normally.
  {
    const uint64_t v_after_clear = type_s3();
    NeuralRerankStatus rst_ac = NeuralRerankStatus::kPending; uint64_t jid_ac = 0;
    engine.NeuralRerankRequest(session3, v_after_clear, 1, &rst_ac, &jid_ac);
    NeuralJobResult jr_ac; jr_ac.status = NeuralRerankStatus::kPending;
    while (jr_ac.status == NeuralRerankStatus::kPending) {
      engine.NeuralRerankPoll(session3, jid_ac, v_after_clear, &jr_ac);
      if (jr_ac.status == NeuralRerankStatus::kPending) Sleep(1);
    }
    if (jr_ac.status != NeuralRerankStatus::kReady && jr_ac.status != NeuralRerankStatus::kSuggestionOnly) ++failures;
  }

  engine.DestroySession(session3);
  engine.ShutdownOwner(&err);
  const bool owner_gone = WaitTestOwnerExit(instance);
  std::printf("NEURAL_OWNER_LAT {\"cold_e2e_ms\":%.3f,\"cold_job_ms\":%.3f,\"cold_score_ms\":%.3f,"
              "\"cold_status\":%d,\"e2e_p50_ms\":%.3f,\"e2e_p95_ms\":%.3f,\"job_p50_ms\":%.3f,"
              "\"job_p95_ms\":%.3f,\"score_p50_ms\":%.3f,\"score_p95_ms\":%.3f,"
              "\"ctx_clear_append_p50_ms\":%.3f,\"ctx_clear_append_p95_ms\":%.3f,"
              "\"ready_count\":%d,\"sug_count\":%d,\"other_count\":%d,\"ctx_clear_ok\":%d,"
              "\"owner_gone\":%d,\"failures\":%d}\n",
              cold_e2e, cold_job, cold_score, static_cast<int>(cold_st),
              pct(e2e_v, 0.50), pct(e2e_v, 0.95), pct(job_v, 0.50), pct(job_v, 0.95),
              pct(score_v, 0.50), pct(score_v, 0.95), pct(ctx_v, 0.50), pct(ctx_v, 0.95),
              ready_count, sug_count, other_count, ctx_clear_ok ? 1 : 0,
              owner_gone ? 1 : 0, failures);
  std::printf("NEURAL_OWNER_LAT_WALL ms=%llu instance=%s\n",
              static_cast<unsigned long long>(NowMs() - wall0), instance.c_str());
  engine.Shutdown();
  return (failures == 0 && owner_gone && ready_count == 30 && sug_count == 0 && other_count == 0 &&
          pct(e2e_v, 0.95) <= 100.0 && ctx_clear_ok) ? 0 : 5;
}

int RunNeuralShutdownOwnerForScript(const std::string& instance) {
  RimeEngine engine;
  engine.SetRemote(true);
  engine.SetRemoteInstance(instance);
  std::string err;
  if (!engine.EnsureReady(&err)) return 1;
  const bool ok = engine.ShutdownOwner(&err);
  engine.Shutdown();
  return ok && WaitTestOwnerExit(instance) ? 0 : 1;
}

static bool SetClipboardTextLocal(const wchar_t* s) {
  for (int attempt = 0; attempt < 8; ++attempt) {
    if (OpenClipboard(nullptr)) {
      EmptyClipboard();
      const size_t bytes = (wcslen(s) + 1) * sizeof(wchar_t);
      HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
      if (h) {
        void* p = GlobalLock(h);
        if (p) std::memcpy(p, s, bytes);
        if (p) GlobalUnlock(h);
        if (p && SetClipboardData(CF_UNICODETEXT, h)) {
          CloseClipboard();
          return true;
        }
        GlobalFree(h);
      }
      CloseClipboard();
    }
    Sleep(5);
  }
  return false;
}

// PLAN-027 native fixture case `voice_cleanup` (AC-03 / V-03).
// Uses in-process fake aaid + loopback .at config (no aaid.exe spawn, no Rime
// engine needed for voice-preview cleanup) and keeps total case under 10s.
int TestVoiceCleanupFixture(int* checks) {
  Checker c{checks, 0};
  using namespace autoime;
  using namespace autoime::test;

  // A. Pure layout and HitTidy routing for kVoicePreview vs other sources.
  {
    AiPanel vp;
    int tidy_calls = 0;
    vp.SetActionHandler([&](AiAction a) { if (a == AiAction::kVoiceTidy) ++tidy_calls; });
    vp.Begin(AiSource::kVoicePreview, L"原稿", AiLocation::kLocal, L"src");
    const RECT body{0, 60, 340, 310};
    for (UINT dpi : {96u, 192u}) {
      vp.Layout(body, dpi);
      const AiPanelLayout& l = vp.layout();
      c.Check(!IsRectEmpty(&l.tidy), "voice source tidy button rect non-empty");
      const RECT others[11] = {l.action[0], l.action[1], l.action[2], l.action[3], l.action[4],
                               l.action[5], l.location_button, l.accept, l.copy, l.cancel,
                               l.input};
      bool disjoint = true;
      for (const auto& r : others) {
        if (!(l.tidy.right <= r.left || l.tidy.left >= r.right ||
              l.tidy.bottom <= r.top || l.tidy.top >= r.bottom)) {
          disjoint = false;
          break;
        }
      }
      c.Check(disjoint, "voice tidy button disjoint from existing controls");
      const POINT center{(l.tidy.left + l.tidy.right) / 2, (l.tidy.top + l.tidy.bottom) / 2};
      c.Check(vp.HitTest(center) == HitTidy, "tidy rect hit-tests to HitTidy");
    }
    vp.ActivateHit(HitTidy);
    KeyEvent k7{};
    k7.vk = '7';
    c.Check(vp.HandleKey(k7, true) && tidy_calls == 2,
            "keyboard 7 and HitTidy both dispatch kVoiceTidy action");
    vp.SetDiffDisplay(L"差异（1 处）：演示");
    vp.ShowResult(L"纯净整理文本", L"本地");
    c.Check(!vp.has_diff_display() && vp.diff_display().empty(),
            "ShowResult clears prior diff display cache");

    AiPanel cp;
    cp.SetActionHandler([&](AiAction a) { if (a == AiAction::kVoiceTidy) ++tidy_calls; });
    cp.Begin(AiSource::kCandidate, L"候选", AiLocation::kLocal, L"src");
    cp.Layout(body, 96);
    c.Check(IsRectEmpty(&cp.layout().tidy), "non-voice source has no tidy button rect");
    cp.ActivateHit(HitTidy);
    c.Check(tidy_calls == 2, "HitTidy on non-voice source does not invoke cleanup");
  }

  const std::string scratch = ScratchDir("vclean");
  ScopeExit cleanup_scratch{[&] { RemoveDirRecursive(scratch); }};
  const std::string ini_path = scratch + "\\settings.ini";
  const std::string cfg_path = scratch + "\\ai-daemon.at";

  ControlledProvider fake_aaid;
  c.Check(fake_aaid.Start(), "cleanup fake aaid started");
  ScopeExit stop_aaid{[&] { fake_aaid.Stop(); }};
  fake_aaid.SetFakeAaid(true, "{\"models\":[{\"provider\":\"loc\",\"model\":\"m-local\"}]}");
  MakeAaidConfigFile(cfg_path, "127.0.0.1:1", fake_aaid.base_url(), fake_aaid.base_url());
  EnvVarGuard aaid_cfg_env(L"AUTOIME_AAID_CONFIG");
  aaid_cfg_env.Set(Utf8Local(cfg_path).c_str());

  UserSettings us;
  us.ai_local_provider = "loc";
  us.ai_local_model = "m-local";
  us.ai_daemon_url = fake_aaid.url();
  us.voice_stream_preview = true;
  us.voice_hotwords_enabled = true;
  us.voice_hotword_terms = "ZXHWKEY99";
  std::string serr;
  c.Check(SaveUserSettings(ini_path, &us, &serr), "cleanup settings saved");
  SettingsFileGuard settings_guard(ini_path);

  HWND host = CreateForegroundHostWindow();
  c.Check(host != nullptr, "cleanup foreground host created");
  ScopeExit close_host{[&] { if (host) DestroyWindow(host); PumpMessages(); }};
  SetFocus(host);
  SetForegroundWindow(host);
  PumpMessages();

  FakeDoc doc(L"正文保持");
  doc.sel_start = doc.sel_end = 4;
  ThreadMgrObj tm(&doc);
  CTextService* raw = AiTestAccess::New(&tm, true);
  ScopeExit cleanup_service{[&] { AiTestAccess::Destroy(raw); }};
  auto& win = AiTestAccess::Win(raw);
  auto& panel = AiTestAccess::Panel(raw);
  ITfContext* ctx = static_cast<ITfContext*>(&doc);

  auto press_keep = [&](WPARAM vk, LPARAM lp = 0) {
    BOOL te = FALSE, de = FALSE;
    raw->OnTestKeyDown(ctx, vk, lp, &te);
    raw->OnKeyDown(ctx, vk, lp, &de);
    return te == TRUE && de == TRUE;
  };
  auto press_fresh = [&](WPARAM vk) {
    AiTestAccess::ClearKeyGuard(raw);
    return press_keep(vk);
  };
  auto poll_ai_preview = [&](int timeout_ms) {
    const uint64_t end = NowMs() + timeout_ms;
    while (NowMs() < end) {
      AiTestAccess::Poll(raw);
      if (panel.state() == AiPanel::State::Preview || panel.state() == AiPanel::State::Error)
        return panel.state() == AiPanel::State::Preview;
      PumpMessages();
      Sleep(10);
    }
    return false;
  };
  auto poll_voice_state = [&](VoicePanel::State st, int timeout_ms) {
    const uint64_t end = NowMs() + timeout_ms;
    while (NowMs() < end) {
      win.voice().Poll();
      if (win.voice().state() == st) return true;
      if (win.voice().state() == VoicePanel::State::Error && st != VoicePanel::State::Error) return false;
      PumpMessages();
      Sleep(10);
    }
    return win.voice().state() == st;
  };
  auto last_chat_body = [&]() -> std::string {
    std::string out;
    for (const auto& r : fake_aaid.requests()) {
      if (r.path.find("chat/completions") != std::string::npos) out = r.body;
    }
    return out;
  };

  // B. Real VoicePanel streaming partials -> offline final -> F4 -> 7 cleanup ->
  //    body audit -> diff view -> Enter returns to voice -> F2 recovers original.
  doc.text = L"正文保持";
  doc.sel_start = doc.sel_end = 4;
  c.Check(AiTestAccess::OpenTsfPanel(raw, ctx, PanelKind::Voice),
          "voice panel opened for end-to-end cleanup");
  c.Check(poll_voice_state(VoicePanel::State::Recording, 3000),
          "simulated voice session reaches Recording via TSF panel");
  const uint64_t pt0 = NowMs();
  while (win.voice().partial_preview().empty() && NowMs() - pt0 < 2500) {
    win.voice().Poll();
    Sleep(10);
  }
  c.Check(win.voice().partial_preview().find(L"PARTIAL_ONLY_SENTINEL") != std::wstring::npos &&
              win.voice().text().empty(),
          "interim partial visible only in preview, commit text still empty");
  win.voice().Stop();
  c.Check(poll_voice_state(VoicePanel::State::Preview, 4000) &&
              win.voice().text() == L"最终整句定稿文字",
          "offline full-sentence final ready in voice preview");

  const int chat_before_open = fake_aaid.CountForPath("chat/completions");
  c.Check(press_fresh(VK_F4) && panel.visible() &&
              panel.source() == AiSource::kVoicePreview &&
              panel.input() == L"最终整句定稿文字" && !win.voice().visible() &&
              fake_aaid.CountForPath("chat/completions") == chat_before_open,
          "F4 from voice preview opens cleanup source with zero requests");

  // F-02 regression: voice final input snapshot must not be editable via Tab,
  // HitInput click, InsertText/Backspace or Ctrl+V; bare 7 must stay tidy action.
  c.Check(press_keep(VK_TAB) && !panel.focus_input() &&
              panel.input() == L"最终整句定稿文字",
          "Tab cannot focus question input on voice preview source");
  panel.ActivateHit(HitInput);
  panel.InsertText(L"篡改注入");
  panel.Backspace();
  KeyEvent cv_key{};
  cv_key.vk = 'V';
  cv_key.mods.ctrl = true;
  const bool clip_seeded = SetClipboardTextLocal(L"CLIPBOARD_SENTINEL_不应进入定稿");
  AiTestAccess::AiKey(raw, ctx, cv_key, true);
  c.Check(clip_seeded && !panel.focus_input() &&
              panel.input() == L"最终整句定稿文字",
          "input click and seeded non-empty clipboard Ctrl+V cannot alter voice snapshot");

  fake_aaid.SetResponse(200, "最终整理后的定稿文字 987654");
  const int writes_before_ai = doc.writes;
  c.Check(press_keep('7'), "key 7 in voice AI panel accepted by TSF key route");
  const bool p1 = poll_ai_preview(3000);
  c.Check(p1 && panel.result() == L"最终整理后的定稿文字 987654",
          "voice tidy preview holds clean model result text");
  c.Check(panel.has_diff_display() &&
              panel.diff_display().find(L"差异（") != std::wstring::npos &&
              panel.diff_display().find(L"最终整理后的定稿文字 987654") != std::wstring::npos,
          "tidy preview renders diff summary while result() stays pure");
  const std::string body1 = last_chat_body();
  c.Check(!body1.empty() &&
              body1.find(WideToUtf8Local(L"最终整句定稿文字")) != std::string::npos &&
              body1.find("ZXHWKEY99") == std::string::npos &&
              body1.find("PARTIAL_ONLY_SENTINEL") == std::string::npos &&
              body1.find("\"audio\"") == std::string::npos &&
              body1.find("base64") == std::string::npos &&
              body1.find("pcm") == std::string::npos,
          "captured provider request carries only final transcript (no audio/partial/hotwords)");

  // Offscreen paint of diff display block must render non-empty content.
  {
    RECT r{};
    GetClientRect(win.hwnd(), &r);
    if (r.right - r.left < 300) r = {0, 0, 420, 320};
    HDC sdc = GetDC(win.hwnd());
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, r.right - r.left, r.bottom - r.top);
    HGDIOBJ old = SelectObject(mdc, bmp);
    RECT fill = {0, 0, r.right - r.left, r.bottom - r.top};
    SetDCBrushColor(mdc, RGB(255, 255, 255));
    FillRect(mdc, &fill, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    panel.Paint(mdc, r, static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT)),
                static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT)), 96);
    int nonwhite = 0;
    const RECT& rr = panel.layout().result;
    for (int y = rr.top + 2; y < rr.bottom - 2 && y < fill.bottom; y += 2) {
      for (int x = rr.left + 2; x < rr.right - 2 && x < fill.right; x += 2) {
        const COLORREF px = GetPixel(mdc, x, y);
        if (px != CLR_INVALID && (GetRValue(px) < 220 || GetGValue(px) < 220 || GetBValue(px) < 220))
          ++nonwhite;
      }
    }
    SelectObject(mdc, old);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(win.hwnd(), sdc);
    c.Check(nonwhite > 10, "voice tidy diff summary rendered in result rect");
  }

  // Enter on AI returns to voice preview without writing editor.
  c.Check(press_keep(VK_RETURN), "Enter on voice cleanup preview handled");
  PumpMessages();
  c.Check(!panel.visible() && win.voice().visible() &&
              win.voice().text() == L"最终整理后的定稿文字 987654" &&
              doc.text == L"正文保持" && doc.writes == writes_before_ai,
          "AI accept returns cleaned text to voice preview with zero editor writes");
  c.Check(press_keep(VK_F2) && win.voice().text() == L"最终整句定稿文字",
          "F2 in returned voice preview restores original transcript");

  // C. Esc from voice AI panel returns to original preview without any request.
  const int chat_before_esc = fake_aaid.CountForPath("chat/completions");
  c.Check(press_fresh(VK_F4) && panel.visible(), "reopen AI from voice preview");
  c.Check(press_keep(VK_ESCAPE) && !panel.visible() && win.voice().visible() &&
              win.voice().text() == L"最终整句定稿文字" &&
              fake_aaid.CountForPath("chat/completions") == chat_before_esc,
          "Esc from voice AI panel returns to voice preview with zero requests");

  // D. User confirms tidied version once; source text not also written and
  //    auto-repeat Enter does not duplicate.
  c.Check(press_fresh(VK_F4) && panel.visible(), "open AI for commit-once flow");
  fake_aaid.SetResponse(200, "最终整理后的定稿文字 987654");
  AiTestAccess::RunAction(raw, AiAction::kVoiceTidy);
  c.Check(poll_ai_preview(3000), "second tidy preview ready");
  const int writes_before_commit = doc.writes;
  c.Check(press_keep(VK_RETURN) && win.voice().visible(), "accept second tidy to voice preview");
  c.Check(press_keep(VK_RETURN) && !win.voice().visible(), "voice preview Enter commits once to editor");
  PumpMessages();
  c.Check(doc.text.find(L"最终整理后的定稿文字 987654") != std::wstring::npos &&
              doc.text.find(L"正文保持最终整句定稿文字") == std::wstring::npos,
          "editor received tidied text only, not source+tidied together");
  const std::wstring text_after_one = doc.text;
  press_keep(VK_RETURN, 1L << 30);  // auto-repeat Enter (bit 30 set)
  BOOL te_r = FALSE, de_r = FALSE;
  raw->OnTestKeyDown(ctx, VK_RETURN, 1L << 30, &te_r);
  raw->OnKeyDown(ctx, VK_RETURN, 1L << 30, &de_r);
  press_keep(VK_RETURN);
  Sleep(30);
  c.Check(doc.text == text_after_one,
          "repeat/extra Enter after single commit never writes source or final twice");

  // E. Failure 503 -> Error -> Enter returns to voice preview -> commit offline original once.
  doc.text = L"保留正文";
  doc.sel_start = doc.sel_end = 4;
  AiTestAccess::ClearKeyGuard(raw);
  c.Check(AiTestAccess::OpenTsfPanel(raw, ctx, PanelKind::Voice), "voice reopened for failure flow");
  win.voice().ShowPreview(L"离线原稿可恢复", L"离线原稿可恢复");
  c.Check(press_fresh(VK_F4) && panel.visible(), "F4 opens AI on offline voice preview");
  fake_aaid.SetResponse(503, "upstream failed");
  press_keep('7');
  c.Check(!poll_ai_preview(3000) && panel.state() == AiPanel::State::Error &&
              doc.text == L"保留正文",
          "HTTP 503 cleanup failure shows error without touching editor");
  c.Check(press_keep(VK_RETURN) && win.voice().visible() &&
              win.voice().text() == L"离线原稿可恢复",
          "Enter on failed cleanup returns to offline voice transcript");
  c.Check(press_keep(VK_RETURN) &&
              doc.text.find(L"离线原稿可恢复") != std::wstring::npos,
          "failed cleanup still allows offline transcript to commit once");
  fake_aaid.SetResponse(200, "正常整理结果");

  // F. No assistant listening (closed loopback port) -> quick Error -> voice preview.
  doc.text = L"无助手原稿保护";
  doc.sel_start = doc.sel_end = 4;
  AiTestAccess::ClearKeyGuard(raw);
  c.Check(AiTestAccess::OpenTsfPanel(raw, ctx, PanelKind::Voice), "voice reopened for no-assistant flow");
  win.voice().ShowPreview(L"无助手离线转写", L"无助手离线转写");
  UserSettings no_ai;
  no_ai.ai_local_provider = "loc";
  no_ai.ai_local_model = "m-local";
  no_ai.ai_daemon_url = "http://127.0.0.1:1";
  SaveUserSettings(ini_path, &no_ai, &serr);
  AiTestAccess::SetSettings(raw, ini_path);
  c.Check(press_fresh(VK_F4) && panel.visible(), "F4 opens AI with unavailable assistant");
  press_keep('7');
  c.Check(!poll_ai_preview(3000) && panel.state() == AiPanel::State::Error &&
              doc.text == L"无助手原稿保护",
          "unavailable assistant reports error without writing editor");
  c.Check(press_keep(VK_RETURN) && win.voice().visible() &&
              win.voice().text() == L"无助手离线转写",
          "no-assistant failure still returns original offline transcript");
  // Restore local settings for timeout & focus tests.
  SaveUserSettings(ini_path, &us, &serr);
  AiTestAccess::SetSettings(raw, ini_path);

  // G. Focus switch after request/return drops stale result and writes nothing.
  doc.text = L"切焦正文保护";
  doc.sel_start = doc.sel_end = 4;
  AiTestAccess::ClearKeyGuard(raw);
  c.Check(AiTestAccess::OpenTsfPanel(raw, ctx, PanelKind::Voice), "voice reopened for focus loss flow");
  win.voice().ShowPreview(L"切焦前语音定稿", L"切焦前语音定稿");
  c.Check(AiTestAccess::OpenAi(raw, ctx), "open AI before focus loss");
  fake_aaid.SetDelayMs(800);
  fake_aaid.SetResponse(200, "切焦后迟到整理稿");
  const int chat_before_g = fake_aaid.CountForPath("chat/completions");
  AiTestAccess::RunAction(raw, AiAction::kVoiceTidy);
  const uint64_t sent0 = NowMs();
  while (fake_aaid.CountForPath("chat/completions") <= chat_before_g && NowMs() - sent0 < 500) {
    PumpMessages();
    Sleep(10);
  }
  raw->OnSetFocus(FALSE);
  c.Check(!panel.visible() && !win.voice().visible(),
          "focus loss closes AI panel and voice preview");
  Sleep(850);
  AiTestAccess::Poll(raw);
  c.Check(!panel.visible() && !win.voice().visible() && doc.text == L"切焦正文保护",
          "late cleanup result after focus switch never reaches editor");
  fake_aaid.SetDelayMs(0);
  raw->OnSetFocus(TRUE);
  SetFocus(host);
  SetForegroundWindow(host);
  PumpMessages();

  // H. Direct budget timeout returns kTimeout with empty text and quick return.
  {
    AiRequest treq;
    treq.action = AiAction::kVoiceTidy;
    treq.location = AiLocation::kLocal;
    treq.input_utf8 = WideToUtf8Local(L"预算超时核对定稿");
    treq.settings = us;
    treq.daemon_url_override = fake_aaid.url();
    treq.config_path_override = cfg_path;
    treq.budget_ms = 450;
    treq.health_timeout_ms = 300;
    fake_aaid.SetDelayMs(1800);
    const uint64_t t0 = NowMs();
    AiResponse tr = ExecuteAiRequest(treq, nullptr);
    const uint64_t elapsed = NowMs() - t0;
    fake_aaid.SetDelayMs(0);
    std::printf("VOICE_CLEANUP_TIMEOUT budget_ms=450 elapsed_ms=%llu status=%d\n",
                static_cast<unsigned long long>(elapsed), static_cast<int>(tr.status));
    c.Check(tr.status == AiResultStatus::kTimeout && tr.text_utf8.empty() && elapsed < 3000,
            "cleanup timeout returns kTimeout with empty text within budget");
  }

  return c.failures;
}
