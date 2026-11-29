// AutoIME shared engine owner (PLAN-078 T-02 prototype, productized by T-03).
//
// One process per interactive user owns librime and the writable user
// dictionary. Clients (TSF DLL, manager, deploy tool) connect to the per-user
// named pipe and forward session operations. Because every session lives in
// this single process, a confirmation learned in one host is immediately
// visible to the next composition in another host, and only this process opens
// %LOCALAPPDATA%\AutoIME\rime\autoime_user.userdb (no LOCK contention).
//
// Startup order: user mutex (single owner) -> RimeEngine deploy/initialize ->
// accept loop. A second instance exits with code 8 so callers use the running
// owner. Clients are authenticated by their token user SID; a mismatching
// client is disconnected before it can touch a session.
#include <windows.h>
#include <sddl.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "engine_client.h"
#include "protocol.h"
#include "../ime/diag.h"
#include "../ime/deployment.h"
#include "../ime/rime_engine.h"
#include "../ime/user_settings.h"
#include "../ime/key_router.h"
#include "engine_ui.h"
#include "personal_lexicon.h"
#include "personal_reading.h"
#include "personal_service.h"

// The protocol lives in autoime::ipc; the server code reads better with the
// short alias.
namespace ipc = autoime::ipc;

void ImeLog(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  std::fprintf(stderr, "[engine] ");
  std::vfprintf(stderr, fmt, args);
  std::fprintf(stderr, "\n");
  va_end(args);
}

namespace {

constexpr const char* kEngineVersion = "autoime-engine 0.3.0/config1";

struct Options {
  std::wstring pipe_name;
  std::string resources_dir;
  std::string user_data_dir;
  std::string instance;  // side-by-side owner (tests, staged upgrades)
  int idle_exit_ms = 0;  // 0 = stay until shutdown/kill
  bool serve = false;
  bool help = false;
  // PLAN-003/PLAN-004 headless operations (one shot, no --serve). They exist so
  // the same transaction the window runs can be exercised and evidenced without
  // a desktop, and so the tray/menu path has a documented manual entry.
  std::string reading_text;      // --reading <text>
  std::string personal_add_text;  // --personal-add <text>
  std::string personal_code;      // --code <syllables>
  std::string personal_delete_text;  // --personal-delete <text>
  bool personal_list = false;
  bool settings_get = false;
  std::string settings_set;  // --settings-set traditional=1,full_width=0,...
  std::string open_ui;       // --open-ui quickadd|settings
  bool show_reading_source = false;
  std::string shared_data_dir;  // --shared-data-dir (reading source)
  // PLAN-004 evidence: replay keys through the owner with the persisted
  // preferences applied. Tokens are single letters/digits or `vk:NAME[:shift]`.
  std::string type_keys;
  bool commit_first = false;
};

RimeEngine g_engine;
std::mutex g_engine_mutex;
std::atomic<int> g_clients{0};
std::atomic<bool> g_stop{false};
std::atomic<uint64_t> g_last_activity_ms{0};

// PLAN-003/PLAN-004 user data owned by this process (the only writer).
autoime::UserSettings g_settings;
autoime::PinyinReadingSource g_readings;
// Per-session settings generation already applied. Sessions that are composing
// keep the configuration their composition started with and pick up the new one
// at the next idle boundary (kKey/kContext).
std::map<uint64_t, uint32_t> g_session_settings;
std::string g_module_dir;

uint64_t NowMs() { return GetTickCount64(); }

std::wstring Utf8ToWide(const std::string& utf8);

// UTF-16 -> UTF-8 for the machine-readable lines this tool prints.
std::string WideToUtf8(const std::wstring& wide) {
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

// Every machine-readable line this tool prints must be valid JSON, so Windows
// paths ("C:\\dir") and messages are escaped before printing.
std::string JsonEscape(const std::string& in) {
  std::string out;
  for (unsigned char c : in) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buffer[8];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
          out += buffer;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  return out;
}

// Case-insensitive path identity for "is this the user dir I own?".
bool SamePath(const std::string& a, const std::string& b) {
  std::string left = a;
  std::string right = b;
  for (char& c : left) {
    if (c == '/') c = '\\';
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  for (char& c : right) {
    if (c == '/') c = '\\';
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  while (!left.empty() && left.back() == '\\') left.pop_back();
  while (!right.empty() && right.back() == '\\') right.pop_back();
  return left == right;
}

void Touch() { g_last_activity_ms.store(NowMs()); }

// ---- user preferences and personal lexicon (PLAN-003 / PLAN-004) ----------

// Applies the persisted output preferences to one session. ascii_mode stays
// per-session (the user's Shift click), so it is never overwritten here.
void ApplySettingsToSession(uint64_t session) {
  if (!session) return;
  autoime::ApplyOutputOptions(
      g_settings, [session](const char* name, bool value) {
        g_engine.SetOption(static_cast<uintptr_t>(session), name, value);
      });
  g_session_settings[session] = g_settings.generation;
}

// A settings change reaches a session at the next safe boundary: an idle
// session picks it up now, a composing one keeps its configuration until the
// composition ends.
void ApplyPendingSettings(uint64_t session, bool allow_while_composing) {
  if (!session) return;
  const uint32_t generation = g_settings.generation;
  const auto applied = g_session_settings.find(session);
  if (applied != g_session_settings.end() && applied->second == generation)
    return;
  if (!allow_while_composing) {
    RimeEngine::Snapshot snapshot;
    if (g_engine.GetContext(static_cast<uintptr_t>(session), &snapshot) &&
        snapshot.is_composing)
      return;
  }
  ApplySettingsToSession(session);
}

bool LoadSettingsFromDisk(std::string* detail) {
  autoime::UserSettings loaded;
  std::string error;
  if (!autoime::LoadUserSettings(&loaded, &error)) {
    if (detail) *detail = error;
    return false;
  }
  g_settings = loaded;
  return true;
}

// Persists the settings through the single writer (this process) and lets every
// idle session pick them up immediately.
bool ApplyAndSaveSettings(const autoime::UserSettings& next, std::string* detail) {
  autoime::UserSettings saved = next;
  saved.generation = g_settings.generation;
  std::string error;
  if (!autoime::SaveUserSettings(&saved, &error)) {
    if (detail) *detail = error.empty() ? "保存失败" : error;
    return false;
  }
  g_settings = saved;
  for (const auto& entry : g_session_settings)
    ApplyPendingSettings(entry.first, false);
  if (detail)
    *detail = "已保存（generation " + std::to_string(g_settings.generation) + "）";
  return true;
}

// Reading source identity/logging without forcing a full deploy (the CLI
// `--reading` probe must work before any dictionary is compiled).
std::string ResolveSharedDataDirForReading(const std::string& module_dir) {
  wchar_t buffer[32768];
  const DWORD n = GetEnvironmentVariableW(L"AUTOIME_RIME_SHARED_DATA_DIR", buffer,
                                          static_cast<DWORD>(32768));
  if (n > 0 && n < 32768) return std::string(buffer, buffer + n);
  if (!module_dir.empty()) {
    const std::string candidate = module_dir + "\\data";
    if (GetFileAttributesW(std::wstring(candidate.begin(), candidate.end()).c_str()) !=
        INVALID_FILE_ATTRIBUTES)
      return candidate;
  }
  HKEY key = nullptr;
  const char* const paths[] = {"SOFTWARE\\WOW6432Node\\Rime\\Weasel",
                               "SOFTWARE\\Rime\\Weasel"};
  for (const char* path : paths) {
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) !=
        ERROR_SUCCESS)
      continue;
    char root[MAX_PATH]{};
    DWORD size = sizeof(root);
    DWORD type = 0;
    const LSTATUS status =
        RegQueryValueExA(key, "WeaselRoot", nullptr, &type,
                         reinterpret_cast<LPBYTE>(root), &size);
    RegCloseKey(key);
    if (status == ERROR_SUCCESS && type == REG_SZ)
      return std::string(root) + "\\data";
  }
  return std::string();
}


// The owner resolves rime.dll + data\ next to its own executable (the
// installed package), before the registry WeaselRoot dev fallback.
std::string SelfDirUtf8() {
  wchar_t path[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return std::string();
  const size_t slash = std::wstring(path, n).find_last_of(L"\\/");
  if (slash == std::wstring::npos) return std::string();
  const int len = WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(slash),
                                      nullptr, 0, nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out(static_cast<size_t>(len), char(0));
  WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(slash), &out[0], len,
                      nullptr, nullptr);
  return out;
}

bool ReadMessage(HANDLE pipe, std::vector<char>* buffer, ipc::Header* header) {
  buffer->resize(ipc::kMaxPayload);
  DWORD read = 0;
  if (!ReadFile(pipe, buffer->data(), static_cast<DWORD>(buffer->size()), &read,
                nullptr)) {
    return false;
  }
  if (read < sizeof(ipc::Header)) return false;
  std::memcpy(header, buffer->data(), sizeof(*header));
  if (header->magic != ipc::kMagic || header->version != ipc::kProtocolVersion)
    return false;
  if (read != sizeof(ipc::Header) + header->payload_len) return false;
  Touch();
  return true;
}

bool WriteMessage(HANDLE pipe, ipc::Op op, uint64_t session,
                  const std::string& payload) {
  ipc::Header header{};
  header.magic = ipc::kMagic;
  header.version = ipc::kProtocolVersion;
  header.op = static_cast<uint16_t>(op);
  header.payload_len = static_cast<uint32_t>(payload.size());
  header.session = session;
  std::string message(reinterpret_cast<const char*>(&header), sizeof(header));
  message += payload;
  DWORD written = 0;
  return WriteFile(pipe, message.data(), static_cast<DWORD>(message.size()),
                   &written, nullptr) &&
         written == message.size();
}

bool ClientIsOwner(HANDLE pipe) {
  ULONG pid = 0;
  if (!GetNamedPipeClientProcessId(pipe, &pid)) return false;
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return false;
  HANDLE token = nullptr;
  const bool opened = OpenProcessToken(process, TOKEN_QUERY, &token) != 0;
  CloseHandle(process);
  if (!opened) return false;
  DWORD size = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<char> buffer(size);
  const bool ok =
      GetTokenInformation(token, TokenUser, buffer.data(), size, &size) != 0;
  CloseHandle(token);
  if (!ok) return false;
  const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
  LPWSTR client_sid = nullptr;
  if (!ConvertSidToStringSidW(user->User.Sid, &client_sid)) return false;
  std::string sid;
  if (!autoime::CurrentUserSidString(&sid, nullptr)) {
    LocalFree(client_sid);
    return false;
  }
  std::wstring wide(sid.begin(), sid.end());
  const bool same = wide == client_sid;
  LocalFree(client_sid);
  return same;
}

void HandleConnection(HANDLE pipe) {
  g_clients.fetch_add(1);
  std::set<uint64_t> sessions;
  // PLAN-078 review F-01: the TSF side forgets a commit without repeating the
  // code, so remember the last confirmed (code, text) per session.
  struct Selected { std::string code; std::string text; };
  std::map<uint64_t, Selected> last_selected;
  std::map<uint64_t, std::string> last_code;
  bool hello_ok = false;
  std::vector<char> buffer;
  ipc::Header header{};
  while (!g_stop.load() && ReadMessage(pipe, &buffer, &header)) {
    const char* payload = buffer.data() + sizeof(ipc::Header);
    const size_t payload_size = header.payload_len;
    ipc::Writer out;
    // PLAN-078 review F-08: every connection must authenticate (kHello) before
    // it can touch sessions; kPing stays open for liveness probes.
    const ipc::Op op = static_cast<ipc::Op>(header.op);
    if (!hello_ok && op != ipc::Op::kHello && op != ipc::Op::kPing) {
      out.I32(0);
      WriteMessage(pipe, op, header.session, out.data());
      continue;
    }
    switch (op) {
      case ipc::Op::kHello: {
        if (!ClientIsOwner(pipe)) {
          out.I32(0);
          out.Str("client user does not match the engine owner");
          out.Str("");
          WriteMessage(pipe, ipc::Op::kHelloReply, 0, out.data());
          CloseHandle(pipe);
          g_clients.fetch_sub(1);
          return;
        }
        hello_ok = true;
        out.I32(1);
        out.Str(kEngineVersion);
        out.Str(g_engine.deployment_version());
        out.Str(g_engine.user_data_dir());
        WriteMessage(pipe, ipc::Op::kHelloReply, 0, out.data());
        break;
      }
      case ipc::Op::kCreateSession: {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        const uintptr_t session = g_engine.CreateSession();
        sessions.insert(static_cast<uint64_t>(session));
        // PLAN-004: a new session reads the persisted output preferences once,
        // so reopening a host never needs a settings visit.
        if (session) ApplySettingsToSession(static_cast<uint64_t>(session));
        out.I32(session != 0 ? 1 : 0);
        out.U64(static_cast<uint64_t>(session));
        WriteMessage(pipe, ipc::Op::kCreateSessionReply, 0, out.data());
        break;
      }
      case ipc::Op::kDestroySession: {
        last_selected.erase(header.session);
        last_code.erase(header.session);
        if (sessions.erase(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_session_settings.erase(header.session);
          g_engine.DestroySession(static_cast<uintptr_t>(header.session));
        }
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kDestroySession, header.session,
                     out.data());
        break;
      }
      case ipc::Op::kKey: {
        ipc::Reader in(payload, payload_size);
        int32_t keysym = 0;
        int32_t modifiers = 0;
        if (!in.I32(&keysym) || !in.I32(&modifiers) ||
            sessions.count(header.session) == 0) {
          out.I32(0);
          WriteMessage(pipe, ipc::Op::kKey, header.session, out.data());
          break;
        }
        bool consumed = false;
        const bool known = sessions.count(header.session) != 0;
        if (known) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          // PLAN-004: the next key after a settings save uses the new values -
          // unless a composition is running, which keeps its own configuration.
          ApplyPendingSettings(header.session, false);
          consumed = g_engine.ProcessKey(static_cast<uintptr_t>(header.session),
                                        keysym, modifiers);
        }
        out.I32(consumed ? 1 : 0);
        out.U8(known ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kKey, header.session, out.data());
        break;
      }
      case ipc::Op::kContext: {
        RimeEngine::Snapshot snapshot;
        const bool known = sessions.count(header.session) != 0;
        bool ok = false;
        if (known) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          ok = g_engine.GetContext(static_cast<uintptr_t>(header.session),
                                   &snapshot);
          if (ok) {
            // PLAN-078 review N-05: a key-driven commit (Space/Return) has no
            // select, so remember the composition code on every context read.
            std::string code = snapshot.preedit_utf8;
            code.erase(std::remove_if(code.begin(), code.end(),
                                      [](unsigned char c) {
                                        return c == ' ' || c == '\t';
                                      }),
                       code.end());
            if (!code.empty()) last_code[header.session] = code;
          }
        }
        if (!ok) {
          out.U64(0);
          out.U8(known ? ipc::kSnapSessionOk : 0);
          out.WStr(std::wstring());
          out.I32(0);
          out.I32(0);
          out.I32(0);
          out.I32(0);
          out.I32(0);
          out.Str("");
          out.Str("");
          out.U32(0);
          WriteMessage(pipe, ipc::Op::kContext, header.session, out.data());
          break;
        }
        uint8_t flags = ipc::kSnapSessionOk;
        if (snapshot.is_composing) flags |= ipc::kSnapComposing;
        if (snapshot.is_last_page) flags |= ipc::kSnapLastPage;
        out.U64(snapshot.version);
        out.U8(flags);
        out.WStr(snapshot.preedit_utf16);
        out.I32(snapshot.preedit_cursor);
        out.I32(snapshot.preedit_sel_start);
        out.I32(snapshot.preedit_sel_end);
        out.I32(snapshot.highlighted);
        out.I32(snapshot.page_no);
        out.Str(snapshot.select_keys);
        out.Str(snapshot.commit_preview_utf8);
        out.U32(static_cast<uint32_t>(snapshot.candidates.size()));
        for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
          out.WStr(snapshot.candidates[i]);
          out.WStr(i < snapshot.labels.size() ? snapshot.labels[i]
                                              : std::wstring());
          out.WStr(i < snapshot.comments.size() ? snapshot.comments[i]
                                                : std::wstring());
        }
        WriteMessage(pipe, ipc::Op::kContext, header.session, out.data());
        break;
      }
      case ipc::Op::kStatus: {
        bool ascii_mode = false;
        bool disabled = false;
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_engine.GetStatus(static_cast<uintptr_t>(header.session), &ascii_mode,
                            &disabled);
        }
        out.I32(ascii_mode ? 1 : 0);
        out.I32(disabled ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kStatus, header.session, out.data());
        break;
      }
      case ipc::Op::kSetOption: {
        ipc::Reader in(payload, payload_size);
        std::string name;
        int32_t value = 0;
        if (in.Str(&name) && in.I32(&value) &&
            sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_engine.SetOption(static_cast<uintptr_t>(header.session),
                             name.c_str(), value != 0);
        }
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kSetOption, header.session, out.data());
        break;
      }
      case ipc::Op::kSelect: {
        ipc::Reader in(payload, payload_size);
        int32_t index = -1;
        bool selected = false;
        if (in.I32(&index) && index >= 0 &&
            sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          // Remember the code that produced the page so a later Forget can
          // replay it without the client having to resend it.
          RimeEngine::Snapshot before;
          if (g_engine.GetContext(static_cast<uintptr_t>(header.session),
                                  &before)) {
            // librime's preedit separates syllables with spaces ("li xian");
            // the replay types raw keys, so remember the code without them.
            std::string code = before.preedit_utf8;
            code.erase(std::remove_if(code.begin(), code.end(),
                                      [](unsigned char c) {
                                        return c == ' ' || c == '\t';
                                      }),
                       code.end());
            last_code[header.session] = code;
          }
          selected = g_engine.SelectCandidateOnPage(
              static_cast<uintptr_t>(header.session),
              static_cast<size_t>(index));
        }
        out.I32(selected ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kSelect, header.session, out.data());
        break;
      }
      case ipc::Op::kCommit: {
        std::string text;
        bool has = false;
        bool literal = false;
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          text = g_engine.TakeCommit(static_cast<uintptr_t>(header.session),
                                     &has, &literal);
        }
        if (literal) {
          // No Rime selection occurred, so a failed edit needs no learning
          // rollback and must not reuse an earlier selection's code.
          last_code.erase(header.session);
          last_selected.erase(header.session);
        } else if (has) {
          const auto code = last_code.find(header.session);
          if (code != last_code.end()) {
            last_selected[header.session] = Selected{code->second, text};
            last_code.erase(code);
          }
        }
        out.I32(has ? 1 : 0);
        out.Str(text);
        WriteMessage(pipe, ipc::Op::kCommit, header.session, out.data());
        break;
      }
      case ipc::Op::kClear: {
        last_code.erase(header.session);
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_engine.ClearComposition(static_cast<uintptr_t>(header.session));
        }
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kClear, header.session, out.data());
        break;
      }
      case ipc::Op::kConfirm: {
        // The host applied the committed text: nothing to undo.
        out.I32(sessions.count(header.session) != 0 ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kConfirm, header.session, out.data());
        break;
      }
      case ipc::Op::kForget: {
        // The host failed to apply an already committed text. librime learned
        // the confirmation at select time, so replay the same code in a
        // scratch session and delete that user-dictionary entry.
        ipc::Reader in(payload, payload_size);
        std::string code, text;
        bool ok = in.Str(&code) && in.Str(&text);
        if (ok && sessions.count(header.session) == 0) ok = false;
        if (ok && code.empty()) {
          const auto remembered = last_selected.find(header.session);
          if (remembered != last_selected.end()) {
            code = remembered->second.code;
            if (text.empty()) text = remembered->second.text;
          }
        }
        // A forget that cannot find the entry is benign: the contract is
        // "do not count this learning", and librime may never have written it.
        bool deleted = false;
        if (ok && !code.empty()) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          const uintptr_t scratch = g_engine.CreateSession();
          if (scratch != 0) {
            for (char c : code) {
              const bool upper = c >= 'A' && c <= 'Z';
              g_engine.ProcessKey(scratch, static_cast<int>(c), upper ? 1 : 0);
            }
            RimeEngine::Snapshot snapshot;
            if (g_engine.GetContext(scratch, &snapshot)) {
              const std::wstring target = Utf8ToWide(text);
              // PLAN-078 review N-05: the confirmed entry may sit on a later
              // page after other learning; walk the pages before giving up.
              for (int page = 0; page < 20; ++page) {
                for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
                  if (snapshot.candidates[i] == target &&
                      g_engine.DeleteCandidateOnPage(scratch, i)) {
                    deleted = true;
                    break;
                  }
                }
                if (deleted || snapshot.is_last_page) break;
                g_engine.ProcessKey(scratch, 0xff56, 0);  // Page_Down
                if (!g_engine.GetContext(scratch, &snapshot)) break;
              }
            }
            g_engine.DestroySession(scratch);
          }
        }
        if (deleted) last_selected.erase(header.session);
        out.I32(ok ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kForget, header.session, out.data());
        break;
      }
      case ipc::Op::kPing: {
        out.U64(NowMs());
        WriteMessage(pipe, ipc::Op::kPing, 0, out.data());
        break;
      }
      case ipc::Op::kDeploy: {
        // A redeploy finalizes librime, which drops every live session; clients
        // recover by recreating their session on the next composition.
        ipc::Reader in(payload, payload_size);
        std::string resources, user_dir;
        bool ok = in.Str(&resources) && in.Str(&user_dir);
        std::string deploy_error;
        if (ok && !user_dir.empty() && !SamePath(g_engine.user_data_dir(), user_dir)) {
          deploy_error = "owner serves a different user data dir";
          ok = false;
        }
        if (ok) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (!resources.empty()) g_engine.SetPaths(resources, g_engine.user_data_dir());
          ok = g_engine.Redeploy(&deploy_error);
        }
        // PLAN-078 review N-04: copy the deploy result under the engine lock;
        // another connection may be inside Redeploy while this reply is built.
        bool fallback = false;
        bool disabled = false;
        std::string schema;
        std::string version;
        std::string detail;
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          fallback = g_engine.fallback();
          disabled = g_engine.disabled();
          schema = g_engine.schema();
          version = g_engine.deployment_version();
          detail = g_engine.deployment_detail();
        }
        out.I32(ok ? 1 : 0);
        out.I32(fallback ? 1 : 0);
        out.I32(disabled ? 1 : 0);
        out.Str(schema);
        out.Str(version);
        out.Str(detail);
        out.Str(deploy_error);
        WriteMessage(pipe, ipc::Op::kDeploy, 0, out.data());
        break;
      }
      case ipc::Op::kOpenUi: {
        ipc::Reader in(payload, payload_size);
        int32_t kind = 0;
        const bool parsed = in.I32(&kind);
        if (parsed)
          autoime::RequestUi(kind == 1 ? autoime::UiKind::kQuickAdd
                                       : autoime::UiKind::kSettings);
        out.I32(parsed ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kOpenUi, 0, out.data());
        break;
      }
      case ipc::Op::kPersonalAdd: {
        ipc::Reader in(payload, payload_size);
        std::string text, reading;
        bool ok = in.Str(&text) && in.Str(&reading);
        bool already = false;
        std::string detail;
        if (!ok) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          ok = autoime::PersonalAdd(g_engine, text, reading, &already, &detail);
          // A redeploy drops every live session; forget the tracked ones so the
          // next composition recreates them.
          g_session_settings.clear();
        }
        out.I32(ok ? 1 : 0);
        out.I32(already ? 1 : 0);
        out.Str(detail);
        WriteMessage(pipe, ipc::Op::kPersonalAdd, 0, out.data());
        break;
      }
      case ipc::Op::kPersonalDelete: {
        ipc::Reader in(payload, payload_size);
        std::string text, reading;
        bool ok = in.Str(&text) && in.Str(&reading);
        int removed = 0;
        std::string detail;
        if (!ok) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          ok = autoime::PersonalDelete(g_engine, text, reading, &removed, &detail);
          g_session_settings.clear();
        }
        out.I32(ok ? 1 : 0);
        out.I32(removed);
        out.Str(detail);
        WriteMessage(pipe, ipc::Op::kPersonalDelete, 0, out.data());
        break;
      }
      case ipc::Op::kPersonalList: {
        autoime::PersonalLexicon lexicon;
        std::string error;
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        lexicon.Load(g_engine.user_data_dir(), &error);
        const std::vector<autoime::PersonalEntry>& entries = lexicon.entries();
        out.I32(1);
        out.U32(static_cast<uint32_t>(entries.size()));
        for (const autoime::PersonalEntry& entry : entries) {
          out.Str(entry.text);
          out.Str(entry.reading);
        }
        WriteMessage(pipe, ipc::Op::kPersonalList, 0, out.data());
        break;
      }
      case ipc::Op::kSettingsGet: {
        out.I32(1);
        out.I32(g_settings.traditional ? 1 : 0);
        out.I32(g_settings.full_width ? 1 : 0);
        out.I32(g_settings.ascii_punct ? 1 : 0);
        out.I32(g_settings.programmer_mode ? 1 : 0);
        out.U32(g_settings.generation);
        WriteMessage(pipe, ipc::Op::kSettingsGet, 0, out.data());
        break;
      }
      case ipc::Op::kSettingsSet: {
        ipc::Reader in(payload, payload_size);
        int32_t traditional = 0, full_width = 0, ascii_punct = 0, programmer = 0;
        bool ok = in.I32(&traditional) && in.I32(&full_width) &&
                  in.I32(&ascii_punct) && in.I32(&programmer);
        std::string detail;
        if (!ok) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          autoime::UserSettings next = g_settings;
          next.traditional = traditional != 0;
          next.full_width = full_width != 0;
          next.ascii_punct = ascii_punct != 0;
          next.programmer_mode = programmer != 0;
          ok = ApplyAndSaveSettings(next, &detail);
        }
        out.I32(ok ? 1 : 0);
        out.Str(detail);
        out.U32(g_settings.generation);
        WriteMessage(pipe, ipc::Op::kSettingsSet, 0, out.data());
        break;
      }
      case ipc::Op::kShutdown: {
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kShutdown, 0, out.data());
        // Finalize librime (which flushes the user dictionary) before the
        // process leaves, then exit without waiting for the accept loop.
        g_stop.store(true);
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_engine.Shutdown();
        }
        std::fflush(stdout);
        std::fflush(stderr);
        ExitProcess(0);
      }
      case ipc::Op::kBye: {
        CloseHandle(pipe);
        g_clients.fetch_sub(1);
        return;
      }
      default:
        break;
    }
  }
  CloseHandle(pipe);
  g_clients.fetch_sub(1);
}

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

bool ParseArgs(int argc, char** argv, Options* options, std::string* error) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&](std::string* out) {
      if (i + 1 >= argc) {
        *error = arg + " needs a value";
        return false;
      }
      *out = argv[++i];
      return true;
    };
    std::string text;
    if (arg == "--serve") {
      options->serve = true;
    } else if (arg == "--help" || arg == "-h") {
      options->help = true;
    } else if (arg == "--pipe") {
      if (!value(&text)) return false;
      options->pipe_name = Utf8ToWide(text);
    } else if (arg == "--resources-dir") {
      if (!value(&options->resources_dir)) return false;
    } else if (arg == "--user-data-dir") {
      if (!value(&options->user_data_dir)) return false;
    } else if (arg == "--instance") {
      if (!value(&options->instance)) return false;
    } else if (arg == "--idle-exit-ms") {
      if (!value(&text)) return false;
      options->idle_exit_ms = std::atoi(text.c_str());
    } else if (arg == "--reading") {
      if (!value(&options->reading_text)) return false;
    } else if (arg == "--personal-add") {
      if (!value(&options->personal_add_text)) return false;
    } else if (arg == "--code") {
      if (!value(&options->personal_code)) return false;
    } else if (arg == "--personal-delete") {
      if (!value(&options->personal_delete_text)) return false;
    } else if (arg == "--personal-list") {
      options->personal_list = true;
    } else if (arg == "--settings-get") {
      options->settings_get = true;
    } else if (arg == "--settings-set") {
      if (!value(&options->settings_set)) return false;
    } else if (arg == "--open-ui") {
      if (!value(&options->open_ui)) return false;
    } else if (arg == "--reading-source") {
      options->show_reading_source = true;
    } else if (arg == "--shared-data-dir") {
      if (!value(&options->shared_data_dir)) return false;
    } else if (arg == "--type") {
      if (!value(&options->type_keys)) return false;
    } else if (arg == "--commit-first") {
      options->commit_first = true;
    } else {
      *error = "unknown argument: " + arg;
      return false;
    }
  }
  return true;
}

// Prints one machine-readable line the harness and the installer can gate on.
void PrintStatus(bool ready, long long deploy_ms, const std::string& error) {
  std::printf("{\"engine\":\"%s\",\"ready\":%s,\"deploy_ms\":%lld,"
              "\"schema\":\"%s\",\"resources_version\":\"%s\","
              "\"resources_dir\":\"%s\",\"user_data_dir\":\"%s\","
              "\"dll\":\"%s\",\"error\":\"%s\"}\n",
              kEngineVersion, ready ? "true" : "false", deploy_ms,
              g_engine.schema().c_str(), g_engine.deployment_version().c_str(),
              g_engine.resources_dir().c_str(), g_engine.user_data_dir().c_str(),
              g_engine.dll_path().c_str(), error.c_str());
  std::fflush(stdout);
}

// Settings/reading-source operations that never touch librime.
int RunFileOperations(const Options& options) {
  if (options.show_reading_source) {
    std::string shared = options.shared_data_dir;
    if (shared.empty()) shared = ResolveSharedDataDirForReading(g_module_dir);
    std::string error;
    if (!g_readings.Load(shared, &error)) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n", error.c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"source\":\"%s\",\"sha256_prefix\":\"%s\","
                "\"bytes\":%llu}\n",
                JsonEscape(g_readings.path()).c_str(), g_readings.sha256_prefix().c_str(),
                static_cast<unsigned long long>(g_readings.bytes()));
    return 0;
  }
  if (options.settings_get) {
    autoime::UserSettings settings;
    std::string error;
    if (!autoime::LoadUserSettings(&settings, &error)) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n", error.c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"path\":\"%s\",\"traditional\":%d,"
                "\"full_width\":%d,\"ascii_punct\":%d,\"programmer_mode\":%d,"
                "\"generation\":%u}\n",
                JsonEscape(autoime::DefaultSettingsPath()).c_str(),
                settings.traditional ? 1 : 0, settings.full_width ? 1 : 0,
                settings.ascii_punct ? 1 : 0,
                settings.programmer_mode ? 1 : 0, settings.generation);
    return 0;
  }
  if (!options.settings_set.empty()) {
    autoime::UserSettings settings;
    std::string error;
    autoime::LoadUserSettings(&settings, &error);
    if (!error.empty()) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n", error.c_str());
      return 1;
    }
    // "traditional=1,full_width=0,ascii_punct=1,programmer_mode=0"
    std::string pending = options.settings_set;
    size_t pos = 0;
    while (pos <= pending.size()) {
      const size_t comma = pending.find(',', pos);
      const std::string pair =
          pending.substr(pos, comma == std::string::npos ? std::string::npos
                                                         : comma - pos);
      const size_t eq = pair.find('=');
      if (eq != std::string::npos) {
        const std::string key = pair.substr(0, eq);
        const bool value = pair.substr(eq + 1) == "1";
        if (key == "traditional") settings.traditional = value;
        else if (key == "full_width") settings.full_width = value;
        else if (key == "ascii_punct") settings.ascii_punct = value;
        else if (key == "programmer_mode") settings.programmer_mode = value;
      }
      if (comma == std::string::npos) break;
      pos = comma + 1;
    }
    if (!autoime::SaveUserSettings(&settings, &error)) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n", error.c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"path\":\"%s\",\"traditional\":%d,"
                "\"full_width\":%d,\"ascii_punct\":%d,\"programmer_mode\":%d,"
                "\"generation\":%u}\n",
                JsonEscape(autoime::DefaultSettingsPath()).c_str(),
                settings.traditional ? 1 : 0, settings.full_width ? 1 : 0,
                settings.ascii_punct ? 1 : 0, settings.programmer_mode ? 1 : 0,
                settings.generation);
    return 0;
  }
  return -1;  // no file-only operation requested
}

bool IsHeadlessOperation(const Options& options) {
  return !options.reading_text.empty() || options.show_reading_source ||
         !options.personal_add_text.empty() ||
         !options.personal_delete_text.empty() || options.personal_list ||
         options.settings_get || !options.settings_set.empty() ||
         !options.open_ui.empty() || !options.type_keys.empty();
}

int RunHeadless(const Options& options, const std::string& pipe_name,
                const std::string& mutex_name) {
  (void)pipe_name;
  (void)mutex_name;
  g_module_dir = SelfDirUtf8();
  const int file_result = RunFileOperations(options);
  if (file_result >= 0) return file_result;

  // Personal-lexicon operations and the window need the engine.
  g_engine.SetModuleDir(g_module_dir);
  g_engine.SetPaths(options.resources_dir, options.user_data_dir);
  std::string error;
  LoadSettingsFromDisk(&error);
  // The personal transaction is owner-side work: make sure we are the owner.
  if (!g_engine.EnsureReady(&error)) {
    std::printf("{\"ok\":false,\"error\":\"engine not ready: %s\"}\n",
                JsonEscape(error).c_str());
    return 4;
  }
  std::string shared = options.shared_data_dir;
  if (shared.empty()) shared = g_engine.shared_data_dir();
  std::string reading_error;
  g_readings.Load(shared, &reading_error);

  if (!options.open_ui.empty()) {
    autoime::UiHost host;
    host.resolve = [](const std::string& text) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::ResolveReading(g_engine, g_readings, text);
    };
    host.add_personal = [](const std::string& text, const std::string& reading,
                           bool* already, std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::PersonalAdd(g_engine, text, reading, already, detail);
    };
    host.remove_personal = [](const std::string& text,
                              const std::string& reading, int* removed,
                              std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::PersonalDelete(g_engine, text, reading, removed, detail);
    };
    host.load_settings = [](autoime::UserSettings* out, std::string* detail) {
      return autoime::LoadUserSettings(out, detail);
    };
    host.save_settings = [](autoime::UserSettings* next, std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return ApplyAndSaveSettings(*next, detail);
    };
    host.version = kEngineVersion;
    host.reading_source = g_readings.path() + " " + g_readings.sha256_prefix();
    if (!autoime::StartUiThread(g_module_dir, host, [] {})) {
      std::printf("{\"ok\":false,\"error\":\"ui unavailable\"}\n");
      return 5;
    }
    autoime::RequestUi(options.open_ui == "settings"
                           ? autoime::UiKind::kSettings
                           : autoime::UiKind::kQuickAdd);
    std::printf("{\"ok\":true,\"ui\":\"%s\"}\n", options.open_ui.c_str());
    std::fflush(stdout);
    // Keep the window alive until the process is closed.
    for (;;) Sleep(1000);
  }
  if (!options.reading_text.empty()) {
    autoime::ReadingResult result;
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      result = autoime::ResolveReading(g_engine, g_readings, options.reading_text);
    }
    if (!result.ok) {
      std::printf("{\"ok\":false,\"text\":\"%s\",\"error\":\"%s\"}\n",
                  JsonEscape(options.reading_text).c_str(),
                  JsonEscape(result.error).c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"text\":\"%s\",\"needs_confirmation\":%s,"
                "\"source\":\"%s\",\"source_sha256_prefix\":\"%s\","
                "\"options\":[",
                JsonEscape(options.reading_text).c_str(),
                result.needs_confirmation() ? "true" : "false",
                JsonEscape(g_readings.path()).c_str(),
                g_readings.sha256_prefix().c_str());
    for (size_t i = 0; i < result.options.size(); ++i) {
      std::printf("%s{\"reading\":\"%s\",\"detail\":\"%s\"}", i ? "," : "",
                  JsonEscape(result.options[i].reading).c_str(),
                  JsonEscape(result.options[i].detail).c_str());
    }
    std::printf("]}\n");
    return 0;
  }
  if (!options.type_keys.empty()) {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    const uintptr_t session = g_engine.CreateSession();
    if (!session) {
      std::printf("{\"ok\":false,\"error\":\"session unavailable\"}\n");
      return 4;
    }
    ApplySettingsToSession(static_cast<uint64_t>(session));
    // Tokens: one letter/digit each, or `vk:NAME[:shift]` for OEM keys.
    size_t pos = 0;
    const std::string& keys = options.type_keys;
    int operations = 0;
    int declined = 0;
    while (pos <= keys.size()) {
      const size_t space = keys.find(' ', pos);
      const std::string token =
          keys.substr(pos, space == std::string::npos ? std::string::npos
                                                      : space - pos);
      pos = space == std::string::npos ? keys.size() + 1 : space + 1;
      if (token.empty()) continue;
      int keysym = 0;
      int mask = 0;
      if (token.compare(0, 3, "vk:") == 0) {
        std::string spec = token.substr(3);
        bool shift = false;
        const size_t colon = spec.rfind(':');
        if (colon != std::string::npos) {
          shift = spec.substr(colon + 1) == "shift";
          spec = spec.substr(0, colon);
        }
        WPARAM vk = 0;
        if (spec == "OEM_1") vk = VK_OEM_1;
        else if (spec == "OEM_PLUS") vk = VK_OEM_PLUS;
        else if (spec == "OEM_COMMA") vk = VK_OEM_COMMA;
        else if (spec == "OEM_MINUS") vk = VK_OEM_MINUS;
        else if (spec == "OEM_PERIOD") vk = VK_OEM_PERIOD;
        else if (spec == "OEM_2") vk = VK_OEM_2;
        else if (spec == "OEM_3") vk = VK_OEM_3;
        else if (spec == "OEM_4") vk = VK_OEM_4;
        else if (spec == "OEM_5") vk = VK_OEM_5;
        else if (spec == "OEM_6") vk = VK_OEM_6;
        else if (spec == "OEM_7") vk = VK_OEM_7;
        keysym = vk ? KeysymForVk(vk, shift) : 0;
        if (shift) mask |= 1;
      } else {
        // A plain token feeds one key per character ("hanzi" = h,a,n,z,i).
        for (char c : token) {
          const int ch = static_cast<unsigned char>(c);
          if (ch == 0) continue;
          const int ch_mask = (c >= 'A' && c <= 'Z') ? 1 : 0;
          if (g_engine.ProcessKey(session, ch, ch_mask)) ++operations;
        }
        continue;
      }
      if (keysym == 0) continue;
      if (g_engine.ProcessKey(session, keysym, mask))
        ++operations;
      else
        ++declined;
    }
    // A key-driven commit (punctuation, symbol, Return) already produced text;
    // a candidate commit is taken below when --commit-first asks for it.
    bool has_direct = false;
    std::string direct = g_engine.TakeCommit(session, &has_direct);
    if (has_direct) g_engine.ConfirmCommit(session);
    RimeEngine::Snapshot snapshot;
    g_engine.GetContext(session, &snapshot);
    std::string preedit_utf8 = snapshot.preedit_utf8;
    std::printf("{\"ok\":true,\"settings\":{\"traditional\":%d,"
                "\"full_width\":%d,\"ascii_punct\":%d,\"programmer_mode\":%d},"
                "\"operations\":%d,\"declined\":%d,\"preedit\":\"%s\","
                "\"commit_preview\":\"%s\","
                "\"candidates\":[",
                g_settings.traditional ? 1 : 0, g_settings.full_width ? 1 : 0,
                g_settings.ascii_punct ? 1 : 0,
                g_settings.programmer_mode ? 1 : 0, operations, declined,
                JsonEscape(preedit_utf8).c_str(),
                JsonEscape(snapshot.commit_preview_utf8).c_str());
    for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
      const std::string text = WideToUtf8(snapshot.candidates[i]);
      std::printf("%s\"%s\"", i ? "," : "", JsonEscape(text).c_str());
    }
    std::printf("]");
    bool committed = has_direct;
    std::string commit = direct;
    if (options.commit_first && !committed) {
      bool has = false;
      if (!snapshot.candidates.empty() &&
          g_engine.SelectCandidateOnPage(session, 0)) {
        commit = g_engine.TakeCommit(session, &has);
        if (has) {
          g_engine.ConfirmCommit(session);
          committed = true;
        }
      }
    }
    std::printf(",\"committed\":\"%s\",\"committed_ok\":%s",
                committed ? JsonEscape(commit).c_str() : "",
                committed ? "true" : "false");
    std::printf("}\n");
    g_engine.DestroySession(session);
    g_session_settings.erase(static_cast<uint64_t>(session));
    return 0;
  }
  if (!options.personal_add_text.empty()) {
    std::string reading = options.personal_code;
    if (reading.empty()) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      const autoime::ReadingResult resolved = autoime::ResolveReading(g_engine, g_readings, options.personal_add_text);
      if (!resolved.ok || resolved.needs_confirmation()) {
        std::printf("{\"ok\":false,\"error\":\"%s\",\"options\":%zu}\n",
                    resolved.ok ? "读音需要确认" : resolved.error.c_str(),
                    resolved.options.size());
        return 1;
      }
      reading = resolved.options[0].reading;
    }
    bool already = false;
    std::string detail;
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    const bool ok = autoime::PersonalAdd(g_engine, options.personal_add_text, reading,
                                           &already, &detail);
    std::printf("{\"ok\":%s,\"already\":%s,\"text\":\"%s\",\"reading\":\"%s\","
                "\"detail\":\"%s\"}\n",
                ok ? "true" : "false", already ? "true" : "false",
                JsonEscape(options.personal_add_text).c_str(),
                JsonEscape(reading).c_str(), JsonEscape(detail).c_str());
    return ok ? 0 : 1;
  }
  if (!options.personal_delete_text.empty()) {
    int removed = 0;
    std::string detail;
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    const bool ok = autoime::PersonalDelete(g_engine, options.personal_delete_text,
                                              options.personal_code, &removed,
                                              &detail);
    std::printf("{\"ok\":%s,\"removed\":%d,\"detail\":\"%s\"}\n",
                ok ? "true" : "false", removed, JsonEscape(detail).c_str());
    return ok ? 0 : 1;
  }
  if (options.personal_list) {
    autoime::PersonalLexicon lexicon;
    std::string list_error;
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    lexicon.Load(g_engine.user_data_dir(), &list_error);
    std::printf("{\"ok\":true,\"path\":\"%s\",\"count\":%zu,\"entries\":[",
                JsonEscape(lexicon.path()).c_str(),
                lexicon.entries().size());
    for (size_t i = 0; i < lexicon.entries().size(); ++i) {
      std::printf("%s{\"text\":\"%s\",\"reading\":\"%s\"}", i ? "," : "",
                  JsonEscape(lexicon.entries()[i].text).c_str(),
                  JsonEscape(lexicon.entries()[i].reading).c_str());
    }
    std::printf("]}\n");
    return 0;
  }
  return 0;
}

// PLAN-078 T-02: an owner that nobody talks to must not keep the user
// dictionary open forever (upgrades, logoff, debugging). The monitor finalizes
// librime before exiting so the last learnings are flushed.
void IdleMonitor(int idle_exit_ms) {
  while (!g_stop.load()) {
    Sleep(500);
    if (g_clients.load() > 0) continue;
    const uint64_t last = g_last_activity_ms.load();
    if (last != 0 && NowMs() - last < static_cast<uint64_t>(idle_exit_ms))
      continue;
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      g_engine.Shutdown();
    }
    std::fflush(stdout);
    std::fflush(stderr);
    ExitProcess(0);
  }
}

}  // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  Options options;
  std::string error;
  if (!ParseArgs(argc, argv, &options, &error)) {
    std::fprintf(stderr, "ERROR bad usage: %s\n", error.c_str());
    return 2;
  }
  if (options.help || (!options.serve && !IsHeadlessOperation(options))) {
    std::printf(
        "usage: autoime_engine.exe --serve [--pipe NAME] [--instance NAME]\n"
        "       --resources-dir DIR --user-data-dir DIR [--idle-exit-ms N]\n"
        "       --reading TEXT | --reading-source\n"
        "       --personal-add TEXT [--code SYLLABLES] | --personal-delete TEXT\n"
        "       --personal-list | --settings-get\n"
        "       --settings-set traditional=1,full_width=0,ascii_punct=1,"
        "programmer_mode=0\n"
        "       --open-ui quickadd|settings\n");
    return options.help ? 0 : 2;
  }
  if (options.user_data_dir.empty()) {
    // Defaults keep the one-shot operations usable from a plain command line.
    options.user_data_dir = deployment::DefaultUserDir();
  }
  if (options.resources_dir.empty()) {
    const std::string module_dir = SelfDirUtf8();
    options.resources_dir = deployment::ResolveResourcesDir(module_dir);
  }
  if (!options.serve) return RunHeadless(options, options.instance, "");
  std::wstring pipe_name = options.pipe_name;
  if (pipe_name.empty() &&
      !autoime::UserPipeName(options.instance, &pipe_name, &error)) {
    std::fprintf(stderr, "ERROR %s\n", error.c_str());
    return 2;
  }
  std::wstring mutex_name;
  if (!autoime::UserMutexName(options.instance, &mutex_name, &error)) {
    std::fprintf(stderr, "ERROR %s\n", error.c_str());
    return 2;
  }
  HANDLE mutex = CreateMutexW(nullptr, FALSE, mutex_name.c_str());
  if (!mutex) {
    std::fprintf(stderr, "ERROR CreateMutex failed (GetLastError=%lu)\n",
                 GetLastError());
    return 2;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    std::printf("{\"engine\":\"%s\",\"ready\":false,\"already_running\":true}\n",
                kEngineVersion);
    std::fflush(stdout);
    return 8;  // another owner is already serving this user
  }

  g_engine.SetModuleDir(SelfDirUtf8());
  g_engine.SetPaths(options.resources_dir, options.user_data_dir);
  const long long deploy_start = static_cast<long long>(NowMs());
  if (!g_engine.EnsureReady(&error)) {
    PrintStatus(false, static_cast<long long>(NowMs()) - deploy_start, error);
    return 4;
  }
  const long long deploy_ms = static_cast<long long>(NowMs()) - deploy_start;
  PrintStatus(true, deploy_ms, "");
  Touch();
  g_module_dir = SelfDirUtf8();

  // PLAN-004: the owner is the single writer of the user preferences; load them
  // once and let new sessions apply them, then host the desktop entry.
  {
    std::string settings_detail;
    if (!LoadSettingsFromDisk(&settings_detail))
      std::fprintf(stderr, "[engine] settings load failed: %s\n",
                   settings_detail.c_str());
    std::string reading_error;
    if (!g_readings.Load(g_engine.shared_data_dir(), &reading_error))
      std::fprintf(stderr, "[engine] reading source unavailable: %s\n",
                   reading_error.c_str());
    autoime::UiHost host;
    host.resolve = [](const std::string& text) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::ResolveReading(g_engine, g_readings, text);
    };
    host.add_personal = [](const std::string& text, const std::string& reading,
                           bool* already, std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::PersonalAdd(g_engine, text, reading, already, detail);
    };
    host.remove_personal = [](const std::string& text,
                              const std::string& reading, int* removed,
                              std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::PersonalDelete(g_engine, text, reading, removed, detail);
    };
    host.load_settings = [](autoime::UserSettings* out, std::string* detail) {
      return autoime::LoadUserSettings(out, detail);
    };
    host.save_settings = [](autoime::UserSettings* next, std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return ApplyAndSaveSettings(*next, detail);
    };
    host.version = kEngineVersion;
    host.reading_source = g_readings.path();
    if (!autoime::StartUiThread(g_module_dir, host, [] {
          g_stop.store(true);
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_engine.Shutdown();
          std::fflush(stdout);
          std::fflush(stderr);
          ExitProcess(0);
        })) {
      std::fprintf(stderr, "[engine] desktop entry unavailable\n");
    }
  }

  // PLAN-078 follow-up: an owner started by the elevated installer must still be
  // usable by the normal-privilege IME. The default DACL depends on the token
  // that created the process, so grant the current user SID explicitly.
  std::string user_sid;
  std::string sid_error;
  PSECURITY_DESCRIPTOR pipe_sd = nullptr;
  SECURITY_ATTRIBUTES pipe_sa{};
  if (autoime::CurrentUserSidString(&user_sid, &sid_error) && !user_sid.empty()) {
    const std::wstring sddl =
        L"D:(A;;GA;;;" + std::wstring(user_sid.begin(), user_sid.end()) + L")";
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &pipe_sd, nullptr)) {
      pipe_sa.nLength = sizeof(pipe_sa);
      pipe_sa.lpSecurityDescriptor = pipe_sd;
      pipe_sa.bInheritHandle = FALSE;
      std::fprintf(stderr, "[engine] pipe dacl user=%s\n", user_sid.c_str());
    }
  }
  HANDLE pipe = INVALID_HANDLE_VALUE;
  bool first = true;
  if (options.idle_exit_ms > 0) {
    std::thread(IdleMonitor, options.idle_exit_ms).detach();
  }
  while (!g_stop.load()) {
    if (pipe == INVALID_HANDLE_VALUE) {
      pipe = CreateNamedPipeW(
          pipe_name.c_str(), PIPE_ACCESS_DUPLEX,
          PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT |
              PIPE_REJECT_REMOTE_CLIENTS,
          16, static_cast<DWORD>(ipc::kMaxPayload),
          static_cast<DWORD>(ipc::kMaxPayload), 0,
          pipe_sd ? &pipe_sa : nullptr);
      if (pipe == INVALID_HANDLE_VALUE) {
        std::fprintf(stderr, "ERROR CreateNamedPipe failed (GetLastError=%lu)\n",
                     GetLastError());
        return 2;
      }
      if (first) {
        std::printf("{\"engine\":\"%s\",\"listening\":true,\"pipe\":\"%ls\"}\n",
                    kEngineVersion, pipe_name.c_str());
        std::fflush(stdout);
        first = false;
      }
    }
    const BOOL connected = ConnectNamedPipe(pipe, nullptr);
    const DWORD last = connected ? ERROR_SUCCESS : GetLastError();
    if (!connected && last != ERROR_PIPE_CONNECTED) {
      CloseHandle(pipe);
      pipe = INVALID_HANDLE_VALUE;
      continue;
    }
    if (g_stop.load()) {
      CloseHandle(pipe);
      pipe = INVALID_HANDLE_VALUE;
      break;
    }
    std::thread(HandleConnection, pipe).detach();
    pipe = INVALID_HANDLE_VALUE;
  }

  g_engine.Shutdown();
  if (mutex) CloseHandle(mutex);
  return 0;
}
