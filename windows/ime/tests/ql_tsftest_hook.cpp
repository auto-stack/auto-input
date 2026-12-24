// PLAN-087 T-04 test-only TSF keystroke simulation bridge (prebuilt in Prepare).
// When external software blocks OS hardware keyboard injection (WH_KEYBOARD_LL
// swallowing), this thread-bound WH_CALLWNDPROC hook lets the probe execute
// official ITfKeystrokeMgr calls on the target host's own TIP thread.
// Installed only on the single target thread and immediately unhooked.
#include <windows.h>
#include <msctf.h>
#include <stdio.h>

static const GUID kQlLookupKeyId = {
    0xb7c3e91a, 0x6f2d, 0x4a85, {0x9e, 0x41, 0x3d, 0x8c, 0x5a, 0x70, 0xf2, 0xb6}};

extern "C" __declspec(dllexport) LRESULT CALLBACK QlCallWndProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode >= 0 && lp != NULL) {
        CWPSTRUCT* cwp = reinterpret_cast<CWPSTRUCT*>(lp);
        if (cwp->message == (WM_APP + 0x517)) {
            const DWORD mode = static_cast<DWORD>(cwp->wParam);
            HRESULT hr = E_FAIL;
            BOOL eaten = FALSE;
            DWORD ctxOk = 0, isTfFocus = 0, docCount = 0;
            ULONG_PTR fgClsid1 = 0;
            HRESULT hrFocus = S_OK, hrIsTf = S_OK;
            int picFromFocus = 0;
            ITfThreadMgr* tm = NULL;
            ITfKeystrokeMgr* ksm = NULL;
            ITfDocumentMgr* dimFocus = NULL;
            ITfContext* picFocus = NULL;
            ITfContext* picEnum = NULL;
            BYTE savedKs[256];
            GetKeyboardState(savedKs);

            HWND winFocus = GetFocus();
            hr = CoCreateInstance(CLSID_TF_ThreadMgr, NULL, CLSCTX_INPROC_SERVER,
                                  IID_ITfThreadMgr, reinterpret_cast<void**>(&tm));
            if (SUCCEEDED(hr) && tm)
                hr = tm->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void**>(&ksm));
            if (tm) {
                BOOL f = FALSE;
                hrIsTf = tm->IsThreadFocus(&f);
                isTfFocus = f ? 1 : 0;
                IEnumTfDocumentMgrs* en = NULL;
                if (SUCCEEDED(tm->EnumDocumentMgrs(&en)) && en) {
                    for (;;) {
                        ITfDocumentMgr* d = NULL;
                        ULONG fetched = 0;
                        if (en->Next(1, &d, &fetched) != S_OK || fetched != 1) break;
                        docCount++;
                        if (!picEnum) d->GetTop(&picEnum);
                        d->Release();
                    }
                    en->Release();
                }
                hrFocus = tm->GetFocus(&dimFocus);
                if (dimFocus) {
                    dimFocus->GetTop(&picFocus);
                    picFromFocus = picFocus ? 1 : 0;
                }
            }
            ITfContext* usePic = picFocus ? picFocus : picEnum;
            ctxOk = usePic ? 1 : 0;
            if (ksm) {
                GUID fgGuid = {0};
                if (SUCCEEDED(ksm->GetForeground(&fgGuid)))
                    fgClsid1 = static_cast<ULONG_PTR>(fgGuid.Data1);
            }

            if (usePic && ksm && mode != 99) {
                if (mode == 0) {
                    hr = ksm->SimulatePreservedKey(usePic, kQlLookupKeyId, &eaten);
                } else if (mode == 1) {
                    BYTE modsKs[256];
                    memcpy(modsKs, savedKs, sizeof(modsKs));
                    modsKs[VK_CONTROL] = 0x80;
                    modsKs[VK_SHIFT] = 0x80;
                    SetKeyboardState(modsKs);
                    BOOL e1 = FALSE, e2 = FALSE, e3 = FALSE;
                    HRESULT h1 = ksm->KeyDown(0x11, 0x001D0001, &e1);
                    HRESULT h2 = ksm->KeyDown(0x10, 0x002A0001, &e2);
                    HRESULT h3 = ksm->KeyDown(0x4C, 0x00260001, &eaten);
                    ksm->KeyUp(0x4C, 0xC0260001, &e3);
                    ksm->KeyUp(0x10, 0xC02A0001, &e2);
                    ksm->KeyUp(0x11, 0xC01D0001, &e1);
                    SetKeyboardState(savedKs);
                    hr = (SUCCEEDED(h1) && SUCCEEDED(h2) && SUCCEEDED(h3)) ? S_OK : E_FAIL;
                }
            }

            wchar_t outPath[MAX_PATH] = {0};
            if (GetEnvironmentVariableW(L"QL_NP_HOOK_OUT", outPath, MAX_PATH) > 0) {
                HANDLE hf = CreateFileW(outPath, GENERIC_WRITE,
                                        FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                if (hf != INVALID_HANDLE_VALUE) {
                    SetFilePointer(hf, 0, NULL, FILE_END);
                    char buf[400];
                    int len = wsprintfA(
                        buf,
                        "mode=%lu hr=0x%08lX hrFocus=0x%08lX eaten=%d ctx=%lu picFromFocus=%d isTfFocus=%lu docs=%lu clsid1=%08lx tid=%lu\r\n",
                        static_cast<unsigned long>(mode), static_cast<unsigned long>(hr),
                        static_cast<unsigned long>(hrFocus), static_cast<int>(eaten),
                        static_cast<unsigned long>(ctxOk), picFromFocus,
                        static_cast<unsigned long>(isTfFocus), static_cast<unsigned long>(docCount),
                        static_cast<unsigned long>(fgClsid1 & 0xffffffffUL),
                        static_cast<unsigned long>(GetCurrentThreadId()));
                    DWORD wr = 0;
                    WriteFile(hf, buf, len, &wr, NULL);
                    CloseHandle(hf);
                }
            }

            if (picFocus) picFocus->Release();
            if (picEnum) picEnum->Release();
            if (dimFocus) dimFocus->Release();
            if (ksm) ksm->Release();
            if (tm) tm->Release();
            return 0;
        }
    }
    return CallNextHookEx(NULL, nCode, wp, lp);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(h);
    return TRUE;
}
