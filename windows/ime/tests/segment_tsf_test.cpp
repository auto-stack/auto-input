#include <initguid.h>
#include "../ime.h"

#include <cstdio>
#include <utility>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

void AutoIMEAddRefObject() {}
void AutoIMEReleaseObject() {}

namespace {

class EditHost final : public ITfContext, public ITfComposition, public ITfRange {
 public:
  explicit EditHost(bool asynchronous, bool reject_request, bool reject_write)
      : asynchronous_(asynchronous), reject_request_(reject_request),
        reject_write_(reject_write) {}

  std::wstring text = L"是 de";
  int writes = 0;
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
  STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION*, ULONG*) override { return E_NOTIMPL; }
  STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
  STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
  STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
  STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
  STDMETHODIMP GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
  STDMETHODIMP GetProperty(REFGUID, ITfProperty**) override { return E_NOTIMPL; }
  STDMETHODIMP GetAppProperty(REFGUID, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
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
  STDMETHODIMP IsEmpty(TfEditCookie, BOOL*) override { return E_NOTIMPL; }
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

bool TestSegmentTsfCommit(const std::string& resources, const std::string& profile) {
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
  if (!test_key(VK_F1, false) || !test_key(VK_F2, false)) return false;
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
  bool ok = test_key(VK_F1, true) && !segment_local() &&
            press_key(VK_F1, false) && segment_local() &&
            press_key(VK_F1, true) && segment_local();
  ok = ok && window.OpenEmoji(nullptr, caret, {});
  if (window.emoji().visible()) {
    service->emoji_context_ = &shortcuts;
    shortcuts.AddRef();
    service->emoji_owner_ = GetFocus();
    service->emoji_generation_ = service->generation_;
    ok = ok && test_key(VK_F1, false) && segment_local() &&
         test_key(VK_F2, true) && window.emoji().visible() &&
         press_key(VK_F2, true) && window.emoji().visible() &&
         press_key(VK_F2, false) && !window.emoji().visible() &&
         window.visible() && segment_local();
  }
  service->OnSetFocus(FALSE);
  if (!ok) {
    std::printf("FAIL candidate key scope or mode transition\n");
    return false;
  }
  engine.DestroySession(session);
  service->rime_session_ = 0;
  return true;
}
