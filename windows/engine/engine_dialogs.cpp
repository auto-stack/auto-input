// AutoInput desktop dialogs - implementation (PLAN-003 T-03, PLAN-004 T-02).
//
// Two small native windows: "添加到个人词库" (paste one entry, save once) and
// "输入设置" (简体/繁体, 半角/全角, 中文/英文标点). Both are created on the
// engine owner's UI thread and talk to the engine through UiHost, so the window
// layer never touches librime or the personal tables directly.
#include "engine_dialogs.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace autoime {
namespace {

constexpr wchar_t kQuickAddClass[] = L"AutoInputQuickAddWindow";
constexpr wchar_t kSettingsClass[] = L"AutoInputSettingsWindow";

enum QuickAddId : int {
  kIdTextLabel = 100,
  kIdTextEdit = 101,
  kIdReadingLabel = 102,
  kIdReadingList = 103,
  kIdStatus = 104,
  kIdSave = 110,
  kIdRemove = 111,
  kIdCancel = 112,
};

enum SettingsId : int {
  kIdSimplified = 200,
  kIdTraditional = 201,
  kIdHalfShape = 202,
  kIdFullShape = 203,
  kIdCnPunct = 204,
  kIdEnPunct = 205,
  kIdProgrammer = 206,
  kIdSettingsStatus = 207,
  kIdSettingsBackup = 208,
  kIdSettingsPreview = 209,
  kIdSettingsRestore = 210,
  kIdEnglishCandidates = 211,
  kIdEnglishPhraseManager = 212,
  kIdAiRemote = 213,
  kIdProgrammingVocabulary = 214,
  kIdProgrammingVocabularyManager = 215,
  kIdSettingsSave = 220,
  kIdSettingsClose = 221,
};

std::wstring Wide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

std::string Utf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

// Layout unit: 1 = one 96-dpi pixel. The dialogs are laid out for 96 dpi and
// scaled once at creation, which is enough for the two small windows.
int ScaleUnit(HWND window) {
  HDC dc = GetDC(window);
  if (!dc) return 1;
  const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
  ReleaseDC(window, dc);
  return dpi <= 0 ? 1 : (dpi * 4 + 191) / 384;  // round(dpi/96) in quarter-steps
}

int S(HWND window, int value) { return value * ScaleUnit(window); }

void SetStatus(HWND status, const std::wstring& text) {
  if (status) SetWindowTextW(status, text.c_str());
}

HFONT DialogFont(HWND window) {
  (void)window;
  NONCLIENTMETRICSW metrics{};
  metrics.cbSize = sizeof(metrics);
  if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics,
                            0)) {
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    if (font) return font;
  }
  return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
}

void ApplyFont(HWND control, HFONT font) {
  if (control && font) SendMessageW(control, WM_SETFONT,
                                    reinterpret_cast<WPARAM>(font), TRUE);
}

// ---------------------------------------------------------------- quick add

struct QuickAddJob;

struct QuickAddState {
  const UiHost* host = nullptr;
  HWND window = nullptr;
  HWND text_label = nullptr;
  HWND edit = nullptr;
  HWND reading_label = nullptr;
  HWND list = nullptr;
  HWND status = nullptr;
  HWND save = nullptr;
  HWND remove = nullptr;
  HWND cancel = nullptr;
  HFONT font = nullptr;
  // Readings offered for `resolved_text`; the second 保存 click stores the
  // selected one. Empty when nothing needed confirmation.
  std::wstring resolved_text;
  std::vector<ReadingOption> options;
  // P003-F4: a save in flight. `worker` is joined before the state is freed.
  bool busy = false;
  bool suppress_change = false;  // the edit was rewritten by the window itself
  QuickAddJob* pending_job = nullptr;
  std::thread worker;
};

QuickAddState* g_quick_add = nullptr;

// Positions every child inside the CURRENT client area (the window is fixed
// size; WM_SIZE only matters for DPI changes).
void QuickAddLayout(QuickAddState* state) {
  RECT rc{};
  GetClientRect(state->window, &rc);
  const int width = rc.right;
  const int height = rc.bottom;
  const int pad = S(state->window, 12);
  const int label_h = S(state->window, 18);
  const int edit_h = S(state->window, 24);
  const int button_w = S(state->window, 96);
  const int button_h = S(state->window, 28);
  const int list_y = pad + label_h * 2 + edit_h + S(state->window, 18);
  const int button_y = height - pad - button_h;
  MoveWindow(state->text_label, pad, pad, width - pad * 2, label_h, TRUE);
  MoveWindow(state->edit, pad, pad + label_h + S(state->window, 4),
             width - pad * 2, edit_h, TRUE);
  MoveWindow(state->reading_label, pad, pad + label_h + edit_h + S(state->window, 12),
             width - pad * 2, label_h, TRUE);
  MoveWindow(state->list, pad, list_y, width - pad * 2,
             (std::max)(S(state->window, 72),
                      button_y - label_h - S(state->window, 24) - list_y),
             TRUE);
  MoveWindow(state->status, pad, button_y - label_h - S(state->window, 6),
             width - pad * 2, label_h, TRUE);
  MoveWindow(state->remove, pad, button_y, button_w + S(state->window, 12),
             button_h, TRUE);
  MoveWindow(state->save, width - pad - button_w * 2 - S(state->window, 8),
             button_y, button_w, button_h, TRUE);
  MoveWindow(state->cancel, width - pad - button_w, button_y, button_w,
             button_h, TRUE);
}

// ---- P003-F4: the save runs off the UI thread ------------------------------
//
// resolve + write + redeploy + verify used to run inside WM_COMMAND. The
// window now shows and paints "正在保存…" first, then a worker runs the
// transaction and posts kQuickAddDone. The worker takes g_engine_mutex inside
// the host callbacks exactly as the UI thread did before; the UI thread never
// holds that mutex while it waits, so a host's keys are served during a save
// and the UI thread cannot deadlock against the worker.

// One save request, owned by the window: created on the UI thread, filled on
// the worker, deleted on the UI thread (or on WM_DESTROY after a join).
struct QuickAddJob {
  std::wstring text;
  bool remove = false;  // "删除该记录": the worker runs the removal transaction
  int removed = 0;      // remove results
  bool removed_ok = false;
  bool chosen = false;  // second click: the reading was already confirmed
  ReadingOption option;
  std::string reading;  // the reading that was saved (or offered alone)
  // resolve results (first click)
  bool resolved_ok = false;
  std::string resolve_error;
  std::vector<ReadingOption> options;
  // add_personal results
  bool saved = false;
  bool ok = false;
  bool already = false;
  std::string detail;
};

constexpr UINT kQuickAddDone = WM_APP + 5;

void QuickAddWorker(const UiHost* host, HWND window, QuickAddJob* job) {
  // Copies, so a host that is re-installed during the run cannot dangle.
  const auto resolve = host ? host->resolve : nullptr;
  const auto add_personal = host ? host->add_personal : nullptr;
  const std::string text_utf8 = Utf8(job->text);
  if (job->remove) {
    const auto remove_personal = host ? host->remove_personal : nullptr;
    job->removed_ok =
        remove_personal
            ? remove_personal(text_utf8, std::string(), &job->removed,
                              &job->detail)
            : false;
    if (!job->removed_ok && job->detail.empty()) job->detail = "删除不可用";
    PostMessageW(window, kQuickAddDone, 0, reinterpret_cast<LPARAM>(job));
    return;
  }
  auto store = [&](const std::string& reading) {
    job->reading = reading;
    job->saved = true;
    job->ok = add_personal ? add_personal(text_utf8, reading, &job->already,
                                          &job->detail)
                           : false;
    if (!job->ok && job->detail.empty()) job->detail = "保存不可用";
  };
  if (job->chosen) {
    store(job->option.reading);
  } else if (resolve) {
    const ReadingResult result = resolve(text_utf8);
    job->resolved_ok = result.ok;
    job->resolve_error = result.error;
    job->options = result.options;
    if (result.ok && result.options.size() == 1)
      store(result.options[0].reading);
  } else {
    job->resolve_error = "保存不可用";
  }
  PostMessageW(window, kQuickAddDone, 0, reinterpret_cast<LPARAM>(job));
}

void QuickAddStart(QuickAddState* state, const std::wstring& text,
                   const ReadingOption& option) {
  if (state->busy || !state->host) return;
  auto* job = new QuickAddJob();
  job->text = text;
  job->chosen = !option.reading.empty();
  job->option = option;
  state->pending_job = job;
  state->busy = true;
  SetStatus(state->status, L"正在保存…");
  EnableWindow(state->save, FALSE);
  EnableWindow(state->remove, FALSE);
  EnableWindow(state->edit, FALSE);
  // Paint the pending state before the first byte is written.
  UpdateWindow(state->status);
  RedrawWindow(state->window, nullptr, nullptr,
               RDW_UPDATENOW | RDW_ALLCHILDREN | RDW_INVALIDATE);
  try {
    state->worker = std::thread(QuickAddWorker, state->host, state->window, job);
  } catch (...) {
    state->busy = false;
    state->pending_job = nullptr;
    delete job;
    EnableWindow(state->save, TRUE);
    EnableWindow(state->remove, TRUE);
    EnableWindow(state->edit, TRUE);
    SetStatus(state->status, L"保存失败：无法启动后台保存（草稿已保留）");
  }
}

// Same pending state as a save, for the one other transaction the window has.
void QuickAddStartRemove(QuickAddState* state, const std::wstring& text) {
  if (state->busy || !state->host) return;
  auto* job = new QuickAddJob();
  job->text = text;
  job->remove = true;
  state->pending_job = job;
  state->busy = true;
  SetStatus(state->status, L"正在删除…");
  EnableWindow(state->save, FALSE);
  EnableWindow(state->remove, FALSE);
  EnableWindow(state->edit, FALSE);
  UpdateWindow(state->status);
  RedrawWindow(state->window, nullptr, nullptr,
               RDW_UPDATENOW | RDW_ALLCHILDREN | RDW_INVALIDATE);
  try {
    state->worker = std::thread(QuickAddWorker, state->host, state->window, job);
  } catch (...) {
    state->busy = false;
    state->pending_job = nullptr;
    delete job;
    EnableWindow(state->save, TRUE);
    EnableWindow(state->remove, TRUE);
    EnableWindow(state->edit, TRUE);
    SetStatus(state->status, L"删除失败：无法启动后台删除（草稿已保留）");
  }
}

// Applies a finished save (UI thread). A failure keeps the draft and, after a
// reading was confirmed, the chosen reading; a successful save clears both.
void QuickAddFinish(QuickAddState* state, const QuickAddJob& job) {
  state->pending_job = nullptr;
  state->busy = false;
  EnableWindow(state->save, TRUE);
  EnableWindow(state->remove, TRUE);
  EnableWindow(state->edit, TRUE);
  const std::string text_utf8 = Utf8(job.text);
  if (job.remove) {
    if (job.removed_ok) {
      SetStatus(state->status,
                Wide(job.removed > 0
                         ? "已删除 " + std::to_string(job.removed) + " 条个人记录"
                         : std::string("个人词库没有该记录（内置词典不受影响）")));
    } else {
      SetStatus(state->status,
                Wide("删除失败：" +
                     (job.detail.empty() ? std::string("未知原因") : job.detail)));
    }
    return;
  }
  auto report = [&]() {
    if (!job.saved) return;
    if (job.ok && job.already) {
      SetStatus(state->status,
                Wide("已存在相同词条（幂等）：" + text_utf8 + " / " + job.reading));
    } else if (job.ok) {
      SetStatus(state->status,
                Wide("已加入个人词库并核验召回：" + text_utf8 + " / " + job.reading +
                     "（" + job.detail + "）"));
      SetWindowTextW(state->edit, L"");
      state->options.clear();
      state->resolved_text.clear();
      SetWindowTextW(state->reading_label,
                     L"读音：保存时自动判定（多音字会请你确认）");
      ShowWindow(state->list, SW_HIDE);
    } else {
      SetStatus(state->status,
                Wide("保存失败：" +
                     (job.detail.empty() ? std::string("未知原因") : job.detail) +
                     "（草稿已保留）"));
    }
  };
  if (job.chosen) {
    report();
    return;
  }
  state->options.clear();
  state->resolved_text.clear();
  SendMessageW(state->list, LB_RESETCONTENT, 0, 0);
  ShowWindow(state->list, SW_HIDE);
  if (!job.resolved_ok) {
    SetStatus(state->status,
              Wide("无法判定读音：" + (job.resolve_error.empty()
                                          ? std::string("未知原因")
                                          : job.resolve_error)));
    SetWindowTextW(state->reading_label, L"读音：—");
    return;
  }
  if (job.options.size() == 1) {
    SetWindowTextW(state->reading_label,
                   Wide("读音：" + job.options[0].reading + "（" +
                        job.options[0].detail + "）")
                       .c_str());
    report();
    return;
  }
  // Genuine ambiguity: only the reading is asked, in this same window.
  state->options = job.options;
  state->resolved_text = job.text;
  for (const ReadingOption& option : job.options) {
    const std::wstring line = Wide(option.reading + "　（" + option.detail + "）");
    SendMessageW(state->list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(line.c_str()));
  }
  SendMessageW(state->list, LB_SETCURSEL, 0, 0);
  ShowWindow(state->list, SW_SHOW);
  SetWindowTextW(
      state->reading_label,
      Wide("读音：该词有多种合理读音（" +
           std::to_string(job.options.size()) + " 条），请选择后再次点击保存")
          .c_str());
  SetStatus(state->status, L"已列出可能的读音，确认后即保存");
}

// P003-F11: the same whitespace set as PinyinReadingSource::TrimText (line
// breaks, tabs, ASCII and ideographic spaces, a pasted BOM).
std::wstring TrimWord(const std::wstring& text) {
  auto space = [](wchar_t c) {
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0xA0 || c == 0x3000 ||
           c == 0xFEFF;
  };
  size_t a = 0;
  size_t b = text.size();
  while (a < b && space(text[a])) ++a;
  while (b > a && space(text[b - 1])) --b;
  return text.substr(a, b - a);
}

void QuickAddSave(QuickAddState* state) {
  if (state->busy) return;
  wchar_t buffer[256] = {};
  GetWindowTextW(state->edit, buffer, 256);
  // A paste can carry line breaks or spaces around the word (P003-F11).
  const std::wstring text = TrimWord(buffer);
  if (text.empty()) {
    SetStatus(state->status, L"请先输入或粘贴词条");
    SetFocus(state->edit);
    return;
  }
  if (text != std::wstring(buffer)) {
    // Show exactly the text that is validated and stored.
    state->suppress_change = true;
    SetWindowTextW(state->edit, text.c_str());
    state->suppress_change = false;
  }
  // Second click with a chosen reading for the same text: store that one.
  if (!state->options.empty() && state->resolved_text == text) {
    const int selected = static_cast<int>(
        SendMessageW(state->list, LB_GETCURSEL, 0, 0));
    if (selected >= 0 &&
        static_cast<size_t>(selected) < state->options.size()) {
      QuickAddStart(state, text, state->options[static_cast<size_t>(selected)]);
      return;
    }
  }
  if (!state->host || !state->host->resolve) return;
  QuickAddStart(state, text, ReadingOption{});
}

void QuickAddRemove(QuickAddState* state) {
  if (state->busy) return;
  wchar_t buffer[256] = {};
  GetWindowTextW(state->edit, buffer, 256);
  const std::wstring text = TrimWord(buffer);
  if (text.empty()) {
    SetStatus(state->status, L"请先输入要删除的词条");
    return;
  }
  const std::wstring question = L"从个人词库删除「" + text + L"」的全部记录？";
  // Test seam (same shape as AUTOIME_PERSONAL_TEST_FAIL_VERIFY): the fixture
  // cannot answer a modal question, so it confirms through the environment.
  wchar_t confirm[4] = {};
  const bool pre_confirmed =
      GetEnvironmentVariableW(L"AUTOIME_QUICKADD_TEST_CONFIRM", confirm, 4) == 1 &&
      confirm[0] == L'1';
  if (!pre_confirmed &&
      MessageBoxW(state->window, question.c_str(), L"删除个人词条",
                  MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
    return;
  if (!state->host || !state->host->remove_personal) return;
  // Final-review finding: the delete did its own redeploy on the UI thread.
  // It now runs on the same worker behind the same painted pending state, so
  // a host's keys are served while the transaction runs.
  QuickAddStartRemove(state, text);
}

LRESULT CALLBACK QuickAddProc(HWND window, UINT message, WPARAM wparam,
                              LPARAM lparam) {
  auto* state =
      reinterpret_cast<QuickAddState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  switch (message) {
    case WM_CREATE: {
      auto* created = new QuickAddState();
      created->window = window;
      created->font = DialogFont(window);
      const int pad = S(window, 12);
      const int label_h = S(window, 18);
      const int edit_h = S(window, 24);
      const int button_w = S(window, 96);
      const int button_h = S(window, 28);
      const int width = S(window, 496);
      const int height = S(window, 336);
      created->text_label = CreateWindowExW(
          0, L"STATIC", L"词条（可直接粘贴完整文本）：", WS_CHILD | WS_VISIBLE,
          pad, pad, width - pad * 2, label_h, window, nullptr,
          GetModuleHandleW(nullptr), nullptr);
      created->edit = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"EDIT", L"",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, pad,
          pad + label_h + S(window, 4), width - pad * 2, edit_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdTextEdit)),
          GetModuleHandleW(nullptr), nullptr);
      SendMessageW(created->edit, EM_SETCUEBANNER, TRUE,
                   reinterpret_cast<LPARAM>(L"例如：奥司他韦"));
      created->reading_label = CreateWindowExW(
          0, L"STATIC", L"读音：保存时自动判定（多音字会请你确认）",
          WS_CHILD | WS_VISIBLE, pad, pad + label_h + edit_h + S(window, 12),
          width - pad * 2, label_h, window, nullptr, GetModuleHandleW(nullptr),
          nullptr);
      created->list = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"LISTBOX", L"",
          WS_CHILD | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY, pad,
          pad + label_h * 2 + edit_h + S(window, 18), width - pad * 2,
          S(window, 108), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdReadingList)),
          GetModuleHandleW(nullptr), nullptr);
      const int button_y = height - pad - button_h;
      created->status = CreateWindowExW(
          0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS, pad,
          button_y - label_h - S(window, 6), width - pad * 2, label_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)),
          GetModuleHandleW(nullptr), nullptr);
      HWND save = CreateWindowExW(
          0, L"BUTTON", L"保存", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
          width - pad - button_w * 2 - S(window, 8), button_y, button_w,
          button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSave)),
          GetModuleHandleW(nullptr), nullptr);
      HWND remove = CreateWindowExW(
          0, L"BUTTON", L"删除该记录", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          pad, button_y, button_w + S(window, 12), button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdRemove)),
          GetModuleHandleW(nullptr), nullptr);
      HWND cancel = CreateWindowExW(
          0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          width - pad - button_w, button_y, button_w, button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCancel)),
          GetModuleHandleW(nullptr), nullptr);
      created->save = save;
      created->remove = remove;
      created->cancel = cancel;
      for (HWND control : {created->text_label, created->edit,
                           created->reading_label, created->list,
                           created->status, save, remove, cancel}) {
        ApplyFont(control, created->font);
      }
      QuickAddLayout(created);
      SetWindowLongPtrW(window, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(created));
      return 0;
    }
    case kQuickAddDone: {
      // P003-F4: the worker finished this save. The window may already be
      // gone (and its HWND recycled) while the queued message was in flight;
      // in that case the state is null and the job was freed by WM_DESTROY.
      auto* job = reinterpret_cast<QuickAddJob*>(lparam);
      if (!state || job != state->pending_job) return 0;
      if (state->worker.joinable()) state->worker.join();
      QuickAddFinish(state, *job);
      delete job;
      return 0;
    }
    case WM_SIZE:
      if (state) QuickAddLayout(state);
      return 0;
    case WM_SHOWWINDOW:
      if (state && wparam) SetFocus(state->edit);
      return 0;
    case WM_COMMAND: {
      if (!state) break;
      const int id = LOWORD(wparam);
      if (id == kIdSave) {
        QuickAddSave(state);
        return 0;
      }
      if (id == kIdRemove) {
        QuickAddRemove(state);
        return 0;
      }
      if (id == kIdCancel) {
        DestroyWindow(window);
        return 0;
      }
      if (id == kIdTextEdit && HIWORD(wparam) == EN_CHANGE) {
        if (state->suppress_change) return 0;
        // A new text invalidates the offered readings.
        wchar_t buffer[256] = {};
        GetWindowTextW(state->edit, buffer, 256);
        if (state->resolved_text != std::wstring(buffer)) {
          state->options.clear();
          state->resolved_text.clear();
          SendMessageW(state->list, LB_RESETCONTENT, 0, 0);
          ShowWindow(state->list, SW_HIDE);
        }
        return 0;
      }
      break;
    }
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_DESTROY:
      if (state) {
        // A save that is still running must end before the state goes away.
        // Closing during a save waits for it (about a second); the UI thread
        // holds no engine lock here, so the worker can always finish.
        if (state->worker.joinable()) state->worker.join();
        delete state->pending_job;
        if (state->font) DeleteObject(state->font);
        if (g_quick_add == state) g_quick_add = nullptr;
        delete state;
      }
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

// ----------------------------------------------------------------- settings

struct SettingsState {
  const UiHost* host = nullptr;
  HWND window = nullptr;
  HWND simplified = nullptr;
  HWND traditional = nullptr;
  HWND half_shape = nullptr;
  HWND full_shape = nullptr;
  HWND cn_punct = nullptr;
  HWND en_punct = nullptr;
  HWND programmer = nullptr;
  HWND english_candidates = nullptr;
  HWND programming_vocabulary = nullptr;
  HWND vocabulary_manager = nullptr;
  HWND emoji_shortcut = nullptr;
  HWND ai_remote = nullptr;
  HWND status = nullptr;
  HWND save = nullptr;
  HWND backup = nullptr;
  HWND preview = nullptr;
  HWND restore = nullptr;
  HFONT font = nullptr;
  UserSettings settings;
  // P004-F7: the persisted values were read. Until then the controls show
  // nothing and 保存 stays disabled, so a later click cannot write the
  // defaults over good values.
  bool loaded = false;
};

SettingsState* g_settings = nullptr;

constexpr wchar_t kSettingsReadFailure[] = L"读取设置失败：";

// Reads the persisted values into the window. False when they cannot be read:
// the reason is shown, the option controls and 保存 stay disabled, and the
// last valid settings are kept. Reopening the window retries the read.
bool SettingsLoadInto(SettingsState* state) {
  if (!state->host || !state->host->load_settings) return false;
  std::string error;
  if (!state->host->load_settings(&state->settings, &error)) {
    state->loaded = false;
    SetStatus(state->status,
              std::wstring(kSettingsReadFailure) +
                  Wide(error.empty() ? std::string("未知原因") : error) +
                  L"。为避免覆盖已有设置，保存已停用；排除问题后请关闭并重新打开「输入设置」。");
    for (HWND control :
         {state->simplified, state->traditional, state->half_shape,
          state->full_shape, state->cn_punct, state->en_punct,
          state->programmer, state->english_candidates, state->emoji_shortcut,
          state->programming_vocabulary,
          state->vocabulary_manager,
          state->ai_remote, state->save}) {
      if (control) EnableWindow(control, FALSE);
    }
    return false;
  }
  state->loaded = true;
  SendMessageW(state->traditional, BM_SETCHECK,
               state->settings.traditional ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->simplified, BM_SETCHECK,
               state->settings.traditional ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(state->full_shape, BM_SETCHECK,
               state->settings.full_width ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->half_shape, BM_SETCHECK,
               state->settings.full_width ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(state->en_punct, BM_SETCHECK,
               state->settings.ascii_punct ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->cn_punct, BM_SETCHECK,
               state->settings.ascii_punct ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(state->programmer, BM_SETCHECK,
               state->settings.programmer_mode ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->english_candidates, BM_SETCHECK,
               state->settings.english_candidates ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->programming_vocabulary, BM_SETCHECK,
               state->settings.programming_vocabulary_learning ? BST_CHECKED
                                                               : BST_UNCHECKED,
               0);
  SendMessageW(state->emoji_shortcut, CB_SETCURSEL,
               static_cast<WPARAM>(state->settings.emoji_shortcut), 0);
  SendMessageW(state->ai_remote, BM_SETCHECK,
               state->settings.ai_remote_enabled ? BST_CHECKED : BST_UNCHECKED, 0);
  for (HWND control :
       {state->simplified, state->traditional, state->half_shape,
        state->full_shape, state->cn_punct, state->en_punct,
        state->programmer, state->english_candidates, state->emoji_shortcut,
        state->programming_vocabulary,
        state->vocabulary_manager,
        state->ai_remote, state->save}) {
    if (control) EnableWindow(control, TRUE);
  }
  // A retry after a failed read replaces the error line.
  SetStatus(state->status, L"");
  return true;
}

bool IsChecked(HWND control) {
  return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

// "已保存" and "谁在什么时候生效" are two facts (P004-F7): the line tells a
// save every session already runs from one that some sessions still wait for.
std::wstring SettingsSavedStatus(const UiHost* host) {
  if (!host || !host->pending_settings_sessions) {
    return L"已保存。已打开窗口的下一次输入生效；正在编辑的组合按原设置完成。";
  }
  const uint32_t pending = host->pending_settings_sessions();
  if (pending == 0) return L"已保存，并已应用到所有窗口。";
  return L"已保存。" + std::to_wstring(pending) +
         L" 个窗口正在编辑组合，将在其下一次输入生效；其余窗口已生效。"
         L"正在编辑的组合按原设置完成。";
}

void SettingsSave(SettingsState* state) {
  if (!state->loaded) return;  // never write values that were not read (F7)
  UserSettings next = state->settings;
  next.traditional = IsChecked(state->traditional) != 0;
  next.full_width = IsChecked(state->full_shape) != 0;
  next.ascii_punct = IsChecked(state->en_punct) != 0;
  next.programmer_mode = IsChecked(state->programmer) != 0;
  next.english_candidates = IsChecked(state->english_candidates);
  next.programming_vocabulary_learning =
      IsChecked(state->programming_vocabulary);
  next.ai_remote_enabled = IsChecked(state->ai_remote);
  const LRESULT shortcut = SendMessageW(state->emoji_shortcut, CB_GETCURSEL, 0, 0);
  if (shortcut >= 0 && shortcut < ARRAYSIZE(kEmojiShortcutLabels))
    next.emoji_shortcut = static_cast<EmojiShortcut>(shortcut);
  std::string error;
  if (!state->host || !state->host->save_settings) {
    SetStatus(state->status, L"保存不可用");
    return;
  }
  if (!state->host->save_settings(&next, &error)) {
    SetStatus(state->status,
              Wide("保存失败：" +
                   (error.empty() ? std::string("未知原因") : error) +
                   "（保留上一次有效设置）"));
    return;
  }
  state->settings = next;
  SetStatus(state->status, SettingsSavedStatus(state->host));
}

bool ChooseProfileFile(HWND owner, bool save, std::wstring* path) {
  wchar_t buffer[MAX_PATH] = L"AutoInput-profile.aipb";
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFilter = L"AutoInput 备份 (*.aipb)\0*.aipb\0所有文件 (*.*)\0*.*\0\0";
  ofn.lpstrFile = buffer;
  ofn.nMaxFile = MAX_PATH;
  ofn.lpstrDefExt = L"aipb";
  ofn.Flags = save ? (OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST)
                   : (OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST);
  const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
  if (!ok) return false;
  *path = buffer;
  return true;
}

std::wstring LayerLine(const char* name, const ProfileLayerInfo& layer) {
  std::wstring label;
  if (std::strcmp(name, "settings") == 0) label = L"设置";
  else if (std::strcmp(name, "phrases") == 0) label = L"短语";
  else if (std::strcmp(name, "terms") == 0) label = L"英文术语";
  else if (std::strcmp(name, "personal") == 0) label = L"个人词库";
  else label = L"学习";
  if (!layer.present) return label + L"：无\r\n";
  return label + L"：" + std::to_wstring(layer.records) + L" 条（" +
         std::to_wstring(layer.files) + L" 个文件）\r\n";
}

std::wstring ProfileSummaryText(const ProfileSummary& summary) {
  std::wstring text = L"备份格式：" + Wide(summary.format) + L"，版本 " +
                      std::to_wstring(summary.version) + L"\r\n创建时间：" +
                      Wide(summary.created_at) + L"\r\n\r\n";
  for (const ProfileLayerInfo& layer : summary.layers)
    text += LayerLine(layer.name.c_str(), layer);
  text += L"\r\n摘要：" + Wide(summary.digest);
  return text;
}

bool PreviewProfile(SettingsState* state, const std::wstring& path,
                    ProfileSummary* summary) {
  if (!state->host || !state->host->preview_profile) {
    SetStatus(state->status, L"备份预览不可用");
    return false;
  }
  std::string error;
  if (!state->host->preview_profile(Utf8(path), summary, &error)) {
    MessageBoxW(state->window, Wide(error).c_str(), L"无法读取备份",
                MB_OK | MB_ICONERROR);
    return false;
  }
  return true;
}

void SettingsBackup(SettingsState* state) {
  std::wstring path;
  if (!ChooseProfileFile(state->window, true, &path)) return;
  if (!state->host || !state->host->backup_profile) {
    SetStatus(state->status, L"备份不可用");
    return;
  }
  SetStatus(state->status, L"正在备份个人数据…");
  UpdateWindow(state->window);
  std::string error;
  if (state->host->backup_profile(Utf8(path), &error)) {
    SetStatus(state->status, L"备份完成：" + path);
    MessageBoxW(state->window, (L"个人数据已写入：\r\n" + path).c_str(),
                L"备份完成", MB_OK | MB_ICONINFORMATION);
  } else {
    SetStatus(state->status, L"备份失败：" +
                                 Wide(error.empty() ? "未知原因" : error));
  }
}

void SettingsPreview(SettingsState* state) {
  std::wstring path;
  if (!ChooseProfileFile(state->window, false, &path)) return;
  ProfileSummary summary;
  if (!PreviewProfile(state, path, &summary)) return;
  MessageBoxW(state->window, ProfileSummaryText(summary).c_str(),
              L"备份预览", MB_OK | MB_ICONINFORMATION);
  SetStatus(state->status, L"已预览：" + path);
}

void SettingsRestore(SettingsState* state) {
  std::wstring path;
  if (!ChooseProfileFile(state->window, false, &path)) return;
  ProfileSummary summary;
  if (!PreviewProfile(state, path, &summary)) return;
  const std::wstring prompt =
      L"将用这个备份替换当前个人档案：\r\n\r\n" + ProfileSummaryText(summary) +
      L"\r\n\r\n恢复前会自动保存一份旧档快照。继续吗？";
  if (MessageBoxW(state->window, prompt.c_str(), L"恢复个人数据",
                  MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
    return;
  if (!state->host || !state->host->restore_profile) {
    SetStatus(state->status, L"恢复不可用");
    return;
  }
  SetStatus(state->status, L"正在校验并恢复个人数据…");
  UpdateWindow(state->window);
  std::string snapshot;
  bool rolled_back = false;
  std::string error;
  if (state->host->restore_profile(Utf8(path), summary.confirm, &snapshot,
                                   &rolled_back, &error)) {
    // The controls still showed the pre-restore values; a later 保存 would
    // write them back over the restored settings.
    SettingsLoadInto(state);
    std::wstring status = L"恢复完成。";
    if (!snapshot.empty()) status += L"旧档快照：" + Wide(snapshot);
    SetStatus(state->status, status);
    MessageBoxW(state->window,
                (status + L"\r\n正在编辑的组合已取消，下一次输入使用恢复后的档案。")
                    .c_str(),
                L"恢复完成", MB_OK | MB_ICONINFORMATION);
  } else {
    SetStatus(state->status,
              std::wstring(L"恢复失败：") +
                  Wide(error.empty() ? "未知原因" : error) +
                  (rolled_back ? L"（已恢复旧档案）" : L"（未改动档案）"));
  }
}

LRESULT CALLBACK SettingsProc(HWND window, UINT message, WPARAM wparam,
                              LPARAM lparam) {
  auto* state = reinterpret_cast<SettingsState*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  switch (message) {
    case WM_CREATE: {
      auto* created = new SettingsState();
      created->window = window;
      created->font = DialogFont(window);
      const int pad = S(window, 14);
      const int row = S(window, 30);
      const int label_w = S(window, 92);
      const int option_w = S(window, 108);
      const int width = S(window, 468);
      const int height = S(window, 432);
      int y = pad;
      auto make_label = [&](const wchar_t* text) {
        HWND control = CreateWindowExW(0, L"STATIC", text,
                                       WS_CHILD | WS_VISIBLE, pad, y + S(window, 4),
                                       label_w, S(window, 18), window, nullptr,
                                       GetModuleHandleW(nullptr), nullptr);
        ApplyFont(control, created->font);
        return control;
      };
      auto make_radio = [&](const wchar_t* text, int id, int x, int w,
                            bool group_start = false) {
        // WS_GROUP opens a new radio group; without it every auto radio button
        // in the dialog shares one group and choosing 全角 would clear 繁体.
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON;
        if (group_start) style |= WS_GROUP;
        HWND control = CreateWindowExW(
            0, L"BUTTON", text, style, x, y + S(window, 2), w, S(window, 22),
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        ApplyFont(control, created->font);
        return control;
      };
      make_label(L"字形：");
      created->simplified =
          make_radio(L"简体", kIdSimplified, pad + label_w, option_w, true);
      created->traditional = make_radio(L"繁体", kIdTraditional,
                                        pad + label_w + option_w, option_w);
      y += row;
      make_label(L"字宽：");
      created->half_shape =
          make_radio(L"半角", kIdHalfShape, pad + label_w, option_w, true);
      created->full_shape = make_radio(
          L"全角（＋）", kIdFullShape, pad + label_w + option_w, option_w);
      y += row;
      make_label(L"标点：");
      created->cn_punct = make_radio(L"中文（；）", kIdCnPunct, pad + label_w,
                                     option_w, true);
      created->en_punct = make_radio(L"英文（;）", kIdEnPunct,
                                     pad + label_w + option_w, option_w);
      y += row;
      created->programmer = CreateWindowExW(
          0, L"BUTTON", L"程序员模式（空闲中文直接提交 ASCII 标点）",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, pad, y,
          width - pad * 2, S(window, 22), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdProgrammer)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->programmer, created->font);
      y += row;
      created->english_candidates = CreateWindowExW(
          0, L"BUTTON", L"英文候选（Ctrl+Shift+Insert 选词）",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, pad, y,
          width - pad * 2 - S(window, 110), S(window, 22), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEnglishCandidates)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->english_candidates, created->font);
      HWND english_phrases = CreateWindowExW(
          0, L"BUTTON", L"英文短语…", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          width - pad - S(window, 104), y, S(window, 104), S(window, 24),
          window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEnglishPhraseManager)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(english_phrases, created->font);
      y += row;
      created->programming_vocabulary = CreateWindowExW(
          0, L"BUTTON", L"学习编程词汇（仅本机跨应用保存）",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, pad, y,
          width - pad * 2 - S(window, 132), S(window, 22), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdProgrammingVocabulary)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->programming_vocabulary, created->font);
      HWND vocabulary_manager = CreateWindowExW(
          0, L"BUTTON", L"编程词库…", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          width - pad - S(window, 124), y, S(window, 124), S(window, 24),
          window,
          reinterpret_cast<HMENU>(
              static_cast<INT_PTR>(kIdProgrammingVocabularyManager)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(vocabulary_manager, created->font);
      created->vocabulary_manager = vocabulary_manager;
      y += row;
      make_label(L"表情快捷键：");
      created->emoji_shortcut = CreateWindowExW(
          0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
          pad + label_w, y + S(window, 2), S(window, 202), S(window, 100),
          window, nullptr, GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->emoji_shortcut, created->font);
      for (const wchar_t* label : kEmojiShortcutLabels)
        SendMessageW(created->emoji_shortcut, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
      y += row;
      created->ai_remote = CreateWindowExW(
          0, L"BUTTON", L"允许 F4 助手远程处理（默认仅本地）",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, pad, y,
          width - pad * 2, S(window, 22), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdAiRemote)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->ai_remote, created->font);
      y += row + S(window, 4);
      // PLAN-005: offline personal-data entry, next to the settings it backs
      // up. The three buttons share one row; the native profile service does
      // the archive work on the owner's profile.
      const int profile_w = S(window, 140);
      const int profile_h = S(window, 26);
      auto make_profile_button = [&](const wchar_t* text, int id, int x) {
        HWND button = CreateWindowExW(
            0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP, x, y,
            profile_w, profile_h, window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        ApplyFont(button, created->font);
        return button;
      };
      created->backup = make_profile_button(L"备份个人数据…", kIdSettingsBackup, pad);
      created->preview = make_profile_button(
          L"预览备份…", kIdSettingsPreview, pad + profile_w + S(window, 8));
      created->restore = make_profile_button(
          L"恢复备份…", kIdSettingsRestore,
          pad + (profile_w + S(window, 8)) * 2);
      y += profile_h + S(window, 8);
      created->status = CreateWindowExW(
          0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, pad, y, width - pad * 2,
          S(window, 34), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSettingsStatus)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->status, created->font);
      const int button_w = S(window, 96);
      const int button_h = S(window, 28);
      const int button_y = height - pad - button_h;
      HWND save = CreateWindowExW(
          0, L"BUTTON", L"保存",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
          width - pad - button_w * 2 - S(window, 8), button_y, button_w,
          button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSettingsSave)),
          GetModuleHandleW(nullptr), nullptr);
      HWND close = CreateWindowExW(
          0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          width - pad - button_w, button_y, button_w, button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSettingsClose)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(save, created->font);
      ApplyFont(close, created->font);
      created->save = save;
      // P004-F7: 保存 stays disabled until the persisted values were read
      // (ShowSettingsDialog binds the host and loads right after creation).
      EnableWindow(save, FALSE);
      SetWindowLongPtrW(window, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(created));
      SettingsLoadInto(created);
      return 0;
    }
    case WM_COMMAND: {
      if (!state) break;
      const int id = LOWORD(wparam);
      if (id == kIdEnglishPhraseManager && state->host) {
        ShowEnglishPhrasesDialog(window, *state->host);
        return 0;
      }
      if (id == kIdProgrammingVocabularyManager && state->host) {
        ShowProgrammingVocabularyDialog(window, *state->host);
        return 0;
      }
      if (id == kIdSettingsSave) {
        SettingsSave(state);
        return 0;
      }
      if (id == kIdSettingsBackup) {
        SettingsBackup(state);
        return 0;
      }
      if (id == kIdSettingsPreview) {
        SettingsPreview(state);
        return 0;
      }
      if (id == kIdSettingsRestore) {
        SettingsRestore(state);
        return 0;
      }
      if (id == kIdSettingsClose) {
        DestroyWindow(window);
        return 0;
      }
      break;
    }
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_DESTROY:
      if (state) {
        if (state->font) DeleteObject(state->font);
        if (g_settings == state) g_settings = nullptr;
        delete state;
      }
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

bool EnsureClass(const wchar_t* name, WNDPROC proc) {
  WNDCLASSEXW existing{};
  existing.cbSize = sizeof(existing);
  if (GetClassInfoExW(GetModuleHandleW(nullptr), name, &existing)) return true;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
  wc.lpszClassName = name;
  return RegisterClassExW(&wc) != 0;
}

// Centers a top-level window on the monitor of `owner`.
void PlaceWindow(HWND window, HWND owner, int width, int height) {
  RECT area{};
  if (owner && GetWindowRect(owner, &area)) {
    HMONITOR monitor = MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor && GetMonitorInfoW(monitor, &info)) area = info.rcWork;
  } else {
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
  }
  const int x = area.left + ((area.right - area.left) - width) / 2;
  const int y = area.top + ((area.bottom - area.top) - height) / 2;
  SetWindowPos(window, HWND_TOP, x, y, width, height, SWP_SHOWWINDOW);
}

// A top-level window sized so its CLIENT area is exactly client_w x client_h
// (the dialogs lay their controls out in client coordinates).
HWND CreateSizedWindow(HWND owner, const wchar_t* class_name,
                       const wchar_t* title, int client_w, int client_h) {
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  RECT rect{0, 0, client_w, client_h};
  AdjustWindowRectEx(&rect, style, FALSE, WS_EX_DLGMODALFRAME);
  const int width = rect.right - rect.left;
  const int height = rect.bottom - rect.top;
  HWND window = CreateWindowExW(
      WS_EX_DLGMODALFRAME, class_name, title, style, CW_USEDEFAULT,
      CW_USEDEFAULT, width, height, owner, nullptr, GetModuleHandleW(nullptr),
      nullptr);
  if (!window) return nullptr;
  PlaceWindow(window, owner, width, height);
  return window;
}

struct EnglishPhraseDialog {
  const UiHost* host = nullptr;
  HWND window = nullptr;
  HWND list = nullptr;
  HWND text = nullptr;
  HWND code = nullptr;
  HWND status = nullptr;
  HWND save = nullptr;
  HWND remove = nullptr;
  HFONT font = nullptr;
  std::vector<EnglishPhrase> entries;
  int selected = -1;
  bool auto_code = true;
  bool filling = false;
};

enum : int {
  kIdEnglishList = 300,
  kIdEnglishText,
  kIdEnglishCode,
  kIdEnglishNew,
  kIdEnglishSave,
  kIdEnglishRemove,
  kIdEnglishReload
};
constexpr wchar_t kEnglishPhraseClass[] = L"AutoInputEnglishPhraseManager";
EnglishPhraseDialog* g_english_phrases = nullptr;

std::wstring ReadDialogText(HWND control) {
  const int length = GetWindowTextLengthW(control);
  std::wstring text(static_cast<size_t>(length) + 1, L'\0');
  text.resize(GetWindowTextW(control, text.data(), length + 1));
  return text;
}

void SelectEnglishRow(EnglishPhraseDialog* state, int index) {
  if (index >= static_cast<int>(state->entries.size())) index = -1;
  state->selected = index;
  state->auto_code = index < 0;
  state->filling = true;
  SendMessageW(state->list, LB_SETCURSEL, index, 0);
  const EnglishPhrase row = index < 0 ? EnglishPhrase{} : state->entries[index];
  SetWindowTextW(state->text, Wide(row.text).c_str());
  SetWindowTextW(state->code, Wide(row.code).c_str());
  state->filling = false;
  EnableWindow(state->remove, index >= 0);
}

bool ReloadEnglishRows(EnglishPhraseDialog* state) {
  std::vector<EnglishPhrase> rows;
  std::string detail;
  if (!state->host || !state->host->list_english_phrases ||
      !state->host->list_english_phrases(&rows, &detail)) {
    SetStatus(state->status, detail.empty() ? L"无法读取英文短语" : Wide(detail));
    EnableWindow(state->save, FALSE);
    EnableWindow(state->remove, FALSE);
    return false;
  }
  state->entries = std::move(rows);
  SendMessageW(state->list, LB_RESETCONTENT, 0, 0);
  for (const auto& row : state->entries) {
    const std::wstring label = Wide(row.code) + L"  " + Wide(row.text);
    SendMessageW(state->list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
  }
  SelectEnglishRow(state, -1);
  EnableWindow(state->save, TRUE);
  SetStatus(state->status, L"");
  return true;
}

void ApplyEnglishRow(EnglishPhraseDialog* state, bool remove) {
  const auto* previous = state->selected < 0 ? nullptr : &state->entries[state->selected];
  if (remove && !previous) return;
  EnglishPhrase edited{Utf8(ReadDialogText(state->code)), Utf8(ReadDialogText(state->text))};
  std::string detail;
  if (!state->host || !state->host->update_english_phrase ||
      !state->host->update_english_phrase(previous, remove ? nullptr : &edited, &detail)) {
    SetStatus(state->status, detail.empty() ? L"英文短语保存失败" : Wide(detail));
    return;
  }
  if (ReloadEnglishRows(state))
    SetStatus(state->status, remove ? L"已删除所选短语" : L"已保存，下次查询即可使用");
}

LRESULT CALLBACK EnglishPhraseProc(HWND window, UINT message, WPARAM wparam,
                                    LPARAM lparam) {
  auto* state = reinterpret_cast<EnglishPhraseDialog*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_CREATE) {
    auto* created = new EnglishPhraseDialog();
    created->window = window;
    created->font = DialogFont(window);
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
    auto control = [=](const wchar_t* type, const wchar_t* text, DWORD style,
                      int x, int y, int width, int height, int id = 0) {
      HWND child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
          S(window, x), S(window, y), S(window, width), S(window, height),
          window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(child, created->font);
      return child;
    };
    created->list = control(L"LISTBOX", L"", WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
                            16, 16, 448, 112, kIdEnglishList);
    control(L"STATIC", L"英文词组", 0, 16, 144, 70, 24);
    created->text = control(L"EDIT", L"", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                            90, 142, 374, 24, kIdEnglishText);
    control(L"STATIC", L"首字母短码", 0, 16, 178, 70, 24);
    created->code = control(L"EDIT", L"", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                            90, 176, 374, 24, kIdEnglishCode);
    SendMessageW(created->code, EM_SETLIMITTEXT, kEnglishCodeMax, 0);
    SendMessageW(created->text, EM_SETLIMITTEXT, 4096, 0);
    control(L"BUTTON", L"新增", WS_TABSTOP, 16, 214, 80, 26, kIdEnglishNew);
    created->save = control(L"BUTTON", L"保存", WS_TABSTOP, 106, 214, 80, 26, kIdEnglishSave);
    created->remove = control(L"BUTTON", L"删除所选", WS_TABSTOP, 196, 214, 96, 26, kIdEnglishRemove);
    control(L"BUTTON", L"重新加载", WS_TABSTOP, 302, 214, 96, 26, kIdEnglishReload);
    created->status = control(L"STATIC", L"", 0, 16, 252, 448, 36);
    return 0;
  }
  if (state && message == WM_COMMAND) {
    const int id = LOWORD(wparam);
    const int notice = HIWORD(wparam);
    if (id == kIdEnglishList && notice == LBN_SELCHANGE) {
      SelectEnglishRow(state, static_cast<int>(SendMessageW(state->list, LB_GETCURSEL, 0, 0)));
    } else if (id == kIdEnglishText && notice == EN_CHANGE && !state->filling && state->auto_code) {
      state->filling = true;
      const auto code = EnglishInitials(Utf8(ReadDialogText(state->text)));
      SetWindowTextW(state->code, Wide(code).c_str());
      state->filling = false;
    } else if (id == kIdEnglishCode && notice == EN_CHANGE && !state->filling) {
      state->auto_code = false;
    } else if (id == kIdEnglishNew) {
      SelectEnglishRow(state, -1);
      SetFocus(state->text);
    } else if (id == kIdEnglishSave || id == kIdEnglishRemove) {
      ApplyEnglishRow(state, id == kIdEnglishRemove);
    } else if (id == kIdEnglishReload) {
      ReloadEnglishRows(state);
    }
    return 0;
  }
  if (state && message == WM_DESTROY) {
    if (state->font && state->font != GetStockObject(DEFAULT_GUI_FONT))
      DeleteObject(state->font);
    if (g_english_phrases == state) g_english_phrases = nullptr;
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    delete state;
    return 0;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

}  // namespace

void ShowQuickAddDialog(HWND owner, const UiHost& host) {
  if (g_quick_add && g_quick_add->window) {
    SetForegroundWindow(g_quick_add->window);
    SetFocus(g_quick_add->edit);
    return;
  }
  if (!EnsureClass(kQuickAddClass, QuickAddProc)) return;
  HWND window = CreateSizedWindow(owner, kQuickAddClass, L"添加到个人词库",
                                  S(owner, 496), S(owner, 336));
  if (!window) return;
  g_quick_add = reinterpret_cast<QuickAddState*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (g_quick_add) g_quick_add->host = &host;
  SetForegroundWindow(window);
}

void ShowSettingsDialog(HWND owner, const UiHost& host) {
  if (g_settings && g_settings->window) {
    SetForegroundWindow(g_settings->window);
    // P004-F7: a window whose read failed (its 保存 is disabled) retries the
    // read the next time the entry is opened.
    if (!g_settings->loaded) SettingsLoadInto(g_settings);
    return;
  }
  if (!EnsureClass(kSettingsClass, SettingsProc)) return;
  HWND window = CreateSizedWindow(owner, kSettingsClass, L"输入设置",
                                  S(owner, 468), S(owner, 432));
  if (!window) return;
  g_settings = reinterpret_cast<SettingsState*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (g_settings) {
    g_settings->host = &host;
    SettingsLoadInto(g_settings);
  }
  SetForegroundWindow(window);
}

void ShowEnglishPhrasesDialog(HWND owner, const UiHost& host) {
  if (g_english_phrases) {
    SetForegroundWindow(g_english_phrases->window);
    return;
  }
  if (!EnsureClass(kEnglishPhraseClass, EnglishPhraseProc)) return;
  HWND window = CreateSizedWindow(owner, kEnglishPhraseClass, L"英文短语管理器",
                                  S(owner, 480), S(owner, 304));
  if (!window) return;
  g_english_phrases = reinterpret_cast<EnglishPhraseDialog*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  g_english_phrases->host = &host;
  ReloadEnglishRows(g_english_phrases);
  SetForegroundWindow(window);
  SetFocus(g_english_phrases->text);
}

struct ProgrammingVocabularyDialog {
  const UiHost* host = nullptr;
  HWND window = nullptr;
  HWND list = nullptr;
  HWND forget = nullptr;
  HWND clear = nullptr;
  HWND status = nullptr;
  HFONT font = nullptr;
  std::vector<ProgrammingVocabularyWord> rows;
  int selected = -1;
};

enum : int {
  kIdVocabularyList = 400,
  kIdVocabularyForget,
  kIdVocabularyClear,
  kIdVocabularyClose
};
constexpr wchar_t kProgrammingVocabularyClass[] =
    L"AutoInputProgrammingVocabularyManager";
ProgrammingVocabularyDialog* g_programming_vocabulary = nullptr;

void SelectVocabularyRow(ProgrammingVocabularyDialog* state, int index) {
  if (index < 0 || index >= static_cast<int>(state->rows.size())) index = -1;
  state->selected = index;
  SendMessageW(state->list, LB_SETCURSEL, index, 0);
  EnableWindow(state->forget, index >= 0);
}

bool ReloadVocabularyRows(ProgrammingVocabularyDialog* state) {
  std::vector<ProgrammingVocabularyWord> rows;
  std::string detail;
  if (!state->host || !state->host->list_programming_vocabulary ||
      !state->host->list_programming_vocabulary(&rows, &detail)) {
    SetStatus(state->status,
              detail.empty() ? L"无法读取个人编程词汇" : Wide(detail));
    EnableWindow(state->forget, FALSE);
    EnableWindow(state->clear, FALSE);
    return false;
  }
  state->rows = std::move(rows);
  SendMessageW(state->list, LB_RESETCONTENT, 0, 0);
  for (const auto& row : state->rows) {
    const std::wstring label =
        Wide(row.text) + L"    手输 " + std::to_wstring(row.typed) +
        L" · 选择 " + std::to_wstring(row.selected);
    SendMessageW(state->list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(label.c_str()));
  }
  SelectVocabularyRow(state, -1);
  EnableWindow(state->clear, !state->rows.empty());
  SetStatus(state->status,
            state->rows.empty() ? L"当前没有已保存的个人编程词汇" : L"");
  return true;
}

LRESULT CALLBACK ProgrammingVocabularyProc(HWND window, UINT message,
                                           WPARAM wparam, LPARAM lparam) {
  auto* state = reinterpret_cast<ProgrammingVocabularyDialog*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (message == WM_CREATE) {
    auto* created = new ProgrammingVocabularyDialog();
    created->window = window;
    created->font = DialogFont(window);
    SetWindowLongPtrW(window, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(created));
    auto control = [=](const wchar_t* type, const wchar_t* text, DWORD style,
                       int x, int y, int width, int height, int id = 0) {
      HWND child = CreateWindowExW(
          0, type, text, WS_CHILD | WS_VISIBLE | style, S(window, x),
          S(window, y), S(window, width), S(window, height), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(child, created->font);
      return child;
    };
    control(L"STATIC",
            L"仅学习你逐键手输的编程词汇；两次完整输入后保存。\r\n"
            L"数据只保存在本机，可在此逐词忘记或清空；密码等敏感字段不学习。",
            0, 16, 14, 448, 38);
    created->list = control(
        L"LISTBOX", L"",
        WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
        16, 58, 448, 176, kIdVocabularyList);
    created->forget =
        control(L"BUTTON", L"忘记所选", WS_TABSTOP, 16, 244, 108, 26,
                kIdVocabularyForget);
    created->clear =
        control(L"BUTTON", L"清空全部…", WS_TABSTOP, 134, 244, 108, 26,
                kIdVocabularyClear);
    control(L"BUTTON", L"关闭", WS_TABSTOP, 360, 244, 104, 26,
            kIdVocabularyClose);
    created->status = control(L"STATIC", L"", 0, 16, 280, 448, 34);
    EnableWindow(created->forget, FALSE);
    EnableWindow(created->clear, FALSE);
    return 0;
  }
  if (state && message == WM_COMMAND) {
    const int id = LOWORD(wparam);
    const int notice = HIWORD(wparam);
    if (id == kIdVocabularyList && notice == LBN_SELCHANGE) {
      SelectVocabularyRow(
          state,
          static_cast<int>(SendMessageW(state->list, LB_GETCURSEL, 0, 0)));
      return 0;
    }
    if (id == kIdVocabularyForget) {
      if (state->selected < 0 ||
          state->selected >= static_cast<int>(state->rows.size()))
        return 0;
      const std::string word = state->rows[state->selected].text;
      std::string detail;
      if (!state->host || !state->host->forget_programming_word ||
          !state->host->forget_programming_word(word, &detail)) {
        SetStatus(state->status, detail.empty() ? L"忘记所选词失败"
                                                : Wide(detail));
        return 0;
      }
      if (ReloadVocabularyRows(state)) SetStatus(state->status, L"已忘记所选词");
      return 0;
    }
    if (id == kIdVocabularyClear) {
      if (MessageBoxW(window,
                      L"清空所有已保存的个人编程词汇吗？\r\n"
                      L"手动英文短语和普通英文候选不会被删除。",
                      L"清空个人编程词汇",
                      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return 0;
      std::string detail;
      if (!state->host || !state->host->clear_programming_vocabulary ||
          !state->host->clear_programming_vocabulary(&detail)) {
        SetStatus(state->status,
                  detail.empty() ? L"清空个人编程词汇失败" : Wide(detail));
        return 0;
      }
      if (ReloadVocabularyRows(state)) SetStatus(state->status, L"已清空个人编程词汇");
      return 0;
    }
    if (id == kIdVocabularyClose) {
      DestroyWindow(window);
      return 0;
    }
  }
  if (message == WM_CLOSE) {
    DestroyWindow(window);
    return 0;
  }
  if (message == WM_DESTROY) {
    if (state) {
      if (state->font) DeleteObject(state->font);
      if (g_programming_vocabulary == state) g_programming_vocabulary = nullptr;
      delete state;
    }
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    return 0;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

void ShowProgrammingVocabularyDialog(HWND owner, const UiHost& host) {
  if (g_programming_vocabulary) {
    SetForegroundWindow(g_programming_vocabulary->window);
    return;
  }
  if (!EnsureClass(kProgrammingVocabularyClass, ProgrammingVocabularyProc))
    return;
  HWND window = CreateSizedWindow(
      owner, kProgrammingVocabularyClass, L"个人编程词汇", S(owner, 480),
      S(owner, 330));
  if (!window) return;
  g_programming_vocabulary = reinterpret_cast<ProgrammingVocabularyDialog*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (!g_programming_vocabulary) return;
  g_programming_vocabulary->host = &host;
  ReloadVocabularyRows(g_programming_vocabulary);
  SetForegroundWindow(window);
}

bool RouteEnglishPhraseDialogMessage(MSG* message) {
  return g_english_phrases &&
         IsDialogMessageW(g_english_phrases->window, message) != FALSE;
}

bool RouteProgrammingVocabularyDialogMessage(MSG* message) {
  return g_programming_vocabulary &&
         IsDialogMessageW(g_programming_vocabulary->window, message) != FALSE;
}

void CloseDialogs() {
  if (g_english_phrases) DestroyWindow(g_english_phrases->window);
  if (g_programming_vocabulary)
    DestroyWindow(g_programming_vocabulary->window);
  if (g_quick_add && g_quick_add->window) DestroyWindow(g_quick_add->window);
  if (g_settings && g_settings->window) DestroyWindow(g_settings->window);
}

}  // namespace autoime
