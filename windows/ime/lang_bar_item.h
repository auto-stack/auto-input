// AutoIME - language bar item (PLAN-078 acceptance follow-up).
//
// The taskbar input indicator shows a TSF text service's own icon only when the
// service registers an ITfLangBarItemButton; without it Windows falls back to
// the language label ("简体"). This item shows the shipped orange "A" icon and
// toggles Chinese/English on click. It is created per thread manager in
// CTextService::Activate and removed in Deactivate.
#ifndef AUTOIME_LANG_BAR_ITEM_H_
#define AUTOIME_LANG_BAR_ITEM_H_

#include <windows.h>
#include <msctf.h>
#include <ctfutb.h>

class CTextService;

class CLangBarItem final : public ITfLangBarItemButton, public ITfSource {
 public:
  explicit CLangBarItem(CTextService* service);
  void Update(bool ascii, bool enabled);
  void Detach() { service_ = nullptr; }

  // IUnknown
  STDMETHODIMP STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
  STDMETHODIMP_(ULONG) STDMETHODCALLTYPE AddRef() override;
  STDMETHODIMP_(ULONG) STDMETHODCALLTYPE Release() override;

  // ITfLangBarItem
  STDMETHODIMP STDMETHODCALLTYPE GetInfo(TF_LANGBARITEMINFO* info) override;
  STDMETHODIMP STDMETHODCALLTYPE GetStatus(DWORD* status) override;
  STDMETHODIMP STDMETHODCALLTYPE Show(BOOL show) override;
  STDMETHODIMP STDMETHODCALLTYPE GetTooltipString(BSTR* text) override;

  // ITfLangBarItemButton
  STDMETHODIMP STDMETHODCALLTYPE OnClick(TfLBIClick click, POINT pt,
                                          const RECT* area) override;
  STDMETHODIMP STDMETHODCALLTYPE InitMenu(ITfMenu* menu) override;
  STDMETHODIMP STDMETHODCALLTYPE OnMenuSelect(UINT id) override;
  STDMETHODIMP STDMETHODCALLTYPE GetIcon(HICON* icon) override;
  STDMETHODIMP STDMETHODCALLTYPE GetText(BSTR* text) override;

  STDMETHODIMP STDMETHODCALLTYPE AdviseSink(REFIID iid, IUnknown* sink,
                                             DWORD* cookie) override;
  STDMETHODIMP STDMETHODCALLTYPE UnadviseSink(DWORD cookie) override;

 private:
  ~CLangBarItem();
  void Notify(DWORD flags);

  LONG refs_ = 1;
  CTextService* service_ = nullptr;
  ITfLangBarItemSink* sink_ = nullptr;
  bool ascii_ = false;
  bool enabled_ = true;
  bool visible_ = true;
};

#endif  // AUTOIME_LANG_BAR_ITEM_H_
