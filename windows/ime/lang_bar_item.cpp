// AutoInput native TSF mode item (PLAN-006).
#include "lang_bar_item.h"

#include <olectl.h>

#include "diag.h"
#include "ime.h"

namespace {

// GUID_LBI_INPUTMODE, the slot Windows uses for the current IME's mode icon.
constexpr GUID kInputModeItem = {
    0x2c77a81e, 0x41cc, 0x4178, {0xa3, 0xa7, 0x5f, 0x8a, 0x98, 0x75, 0x68, 0xe6}};
constexpr DWORD kSinkCookie = 1;
constexpr UINT kProgrammerMode = 3;
constexpr UINT kSymbols = 4;
constexpr UINT kStrokes = 5;

struct MenuItem {
  UINT id;
  const wchar_t* label;
};
constexpr MenuItem kCommands[] = {
    {1, L"输入设置…"},
    {2, L"添加到个人词库…"},
    {kProgrammerMode, L"程序员模式"},
    {kSymbols, L"插入符号…"},
    {kStrokes, L"笔画查字…"},
};

}  // namespace

CLangBarItem::CLangBarItem(CTextService* service) : service_(service) {
  AutoIMEAddRefObject();
}

CLangBarItem::~CLangBarItem() {
  if (sink_) sink_->Release();
  AutoIMEReleaseObject();
}

STDMETHODIMP CLangBarItem::QueryInterface(REFIID iid, void** out) {
  if (!out) return E_INVALIDARG;
  *out = nullptr;
  if (iid == IID_IUnknown || iid == IID_ITfLangBarItemButton)
    *out = static_cast<ITfLangBarItemButton*>(this);
  else if (iid == IID_ITfLangBarItem)
    *out = static_cast<ITfLangBarItem*>(this);
  else if (iid == IID_ITfSource)
    *out = static_cast<ITfSource*>(this);
  else
    return E_NOINTERFACE;
  AddRef();
  return S_OK;
}

STDMETHODIMP_(ULONG) CLangBarItem::AddRef() {
  return InterlockedIncrement(&refs_);
}

STDMETHODIMP_(ULONG) CLangBarItem::Release() {
  const LONG refs = InterlockedDecrement(&refs_);
  if (!refs) delete this;
  return refs;
}

STDMETHODIMP CLangBarItem::AdviseSink(REFIID iid, IUnknown* sink,
                                     DWORD* cookie) {
  if (!sink || !cookie) return E_INVALIDARG;
  if (iid != IID_ITfLangBarItemSink) return CONNECT_E_CANNOTCONNECT;
  if (sink_) return CONNECT_E_ADVISELIMIT;
  const HRESULT hr = sink->QueryInterface(IID_PPV_ARGS(&sink_));
  if (SUCCEEDED(hr)) {
    *cookie = kSinkCookie;
    ImeLog("langbar sink advised");
  }
  return hr;
}

STDMETHODIMP CLangBarItem::UnadviseSink(DWORD cookie) {
  if (cookie != kSinkCookie || !sink_) return CONNECT_E_NOCONNECTION;
  auto* sink = sink_;
  sink_ = nullptr;
  sink->Release();
  return S_OK;
}

void CLangBarItem::Notify(DWORD flags) {
  if (!sink_ || !flags) return;
  auto* sink = sink_;
  sink->AddRef();
  sink->OnUpdate(flags);
  sink->Release();
}

void CLangBarItem::Update(bool ascii, bool enabled) {
  DWORD flags = 0;
  if (ascii_ != ascii) flags |= TF_LBI_ICON | TF_LBI_TEXT | TF_LBI_TOOLTIP;
  if (enabled_ != enabled) flags |= TF_LBI_STATUS | TF_LBI_TOOLTIP;
  ascii_ = ascii;
  enabled_ = enabled;
  Notify(flags);
}

STDMETHODIMP CLangBarItem::GetInfo(TF_LANGBARITEMINFO* info) {
  if (!info) return E_INVALIDARG;
  *info = {};
  info->clsidService = CLSID_AutoIMETextService;
  info->guidItem = kInputModeItem;
  info->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_BTN_MENU |
                  TF_LBI_STYLE_SHOWNINTRAY | TF_LBI_STYLE_HIDDENSTATUSCONTROL;
  info->ulSort = 1;
  wcscpy_s(info->szDescription, L"AutoInput 输入模式");
  return S_OK;
}

STDMETHODIMP CLangBarItem::GetStatus(DWORD* status) {
  if (!status) return E_INVALIDARG;
  *status = visible_ ? 0 : TF_LBI_STATUS_HIDDEN;
  if (!enabled_) *status |= TF_LBI_STATUS_DISABLED;
  return S_OK;
}

STDMETHODIMP CLangBarItem::Show(BOOL show) {
  const bool visible = show != FALSE;
  if (visible_ != visible) {
    visible_ = visible;
    Notify(TF_LBI_STATUS);
  }
  return S_OK;
}

STDMETHODIMP CLangBarItem::GetTooltipString(BSTR* text) {
  if (!text) return E_INVALIDARG;
  *text = SysAllocString(ascii_ ? L"AutoInput - 英文" : L"AutoInput - 中文");
  return *text ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CLangBarItem::OnClick(TfLBIClick click, POINT point, const RECT*) {
  if (!service_ || !enabled_) return S_OK;
  if (click == TF_LBI_CLK_LEFT) {
    ImeLog("langbar left click");
    service_->OnLangBarToggleMode();
  } else if (click == TF_LBI_CLK_RIGHT) {
    ImeLog("langbar right click");
    HMENU menu = CreatePopupMenu();
    if (!menu) return E_OUTOFMEMORY;
    for (const auto& item : kCommands) {
      const bool checked = item.id == kProgrammerMode && service_->ProgrammerModeChecked();
      AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0), item.id, item.label);
    }
    const UINT chosen = service_->ShowLangBarMenu(point, menu);
    DestroyMenu(menu);
    if (chosen) OnMenuSelect(chosen);
  }
  return S_OK;
}

STDMETHODIMP CLangBarItem::InitMenu(ITfMenu* menu) {
  if (!menu) return E_INVALIDARG;
  for (const auto& item : kCommands) {
    const DWORD flags = item.id == kProgrammerMode && service_ && service_->ProgrammerModeChecked()
                            ? TF_LBMENUF_CHECKED : 0;
    const HRESULT hr = menu->AddMenuItem(
        item.id, flags, nullptr, 0, item.label,
        static_cast<ULONG>(wcslen(item.label)), nullptr);
    if (FAILED(hr)) return hr;
  }
  return S_OK;
}

STDMETHODIMP CLangBarItem::OnMenuSelect(UINT id) {
  if (!service_) return S_OK;
  if (id == kCommands[0].id) {
    diag::Event("menu", "settings");
    return service_->OpenSettings() ? S_OK : E_FAIL;
  }
  if (id == kCommands[1].id) {
    diag::Event("menu", "quick_add");
    return service_->OpenQuickAdd() ? S_OK : E_FAIL;
  }
  if (id == kProgrammerMode) return service_->ToggleProgrammerMode() ? S_OK : E_FAIL;
  if (id == kStrokes) return service_->OpenStrokeChoices() ? S_OK : E_FAIL;
  if (id == kSymbols) return service_->OpenSymbolChoices() ? S_OK : E_FAIL;
  return E_INVALIDARG;
}

STDMETHODIMP CLangBarItem::GetIcon(HICON* icon) {
  if (!icon) return E_INVALIDARG;
  const int size = GetSystemMetrics(SM_CXSMICON);
  *icon = static_cast<HICON>(LoadImageW(g_hInst, MAKEINTRESOURCEW(ascii_ ? 3 : 2),
                                        IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
  return *icon ? S_OK : E_FAIL;
}

STDMETHODIMP CLangBarItem::GetText(BSTR* text) {
  if (!text) return E_INVALIDARG;
  *text = SysAllocString(ascii_ ? L"英" : L"中");
  return *text ? S_OK : E_OUTOFMEMORY;
}
