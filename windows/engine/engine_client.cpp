// AutoIME shared-engine client implementation (PLAN-078 T-02 prototype).
#include "engine_client.h"

#include "../../core/neural_ipc.h"
#include "../../core/neural_job.h"
#include "../ime/english_candidates.h"
#include "../ime/deployment.h"
#include "../ime/offline_lookup.h"

#include <sddl.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace autoime {
namespace {

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                    static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(n), wchar_t());
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                      &wide[0], n);
  return wide;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  std::string text(static_cast<size_t>(n), char());
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                      &text[0], n, nullptr, nullptr);
  return text;
}

std::string WinError(const char* what, DWORD code) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), " (GetLastError=%lu)", code);
  return std::string(what) + buf;
}

bool TokenUserSid(std::string* sid, std::string* error) {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    *error = WinError("OpenProcessToken failed", GetLastError());
    return false;
  }
  DWORD size = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<char> buffer(size);
  const bool ok =
      GetTokenInformation(token, TokenUser, buffer.data(), size, &size) != 0;
  CloseHandle(token);
  if (!ok) {
    *error = WinError("GetTokenInformation(TokenUser) failed", GetLastError());
    return false;
  }
  const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
  LPWSTR text = nullptr;
  if (!ConvertSidToStringSidW(user->User.Sid, &text)) {
    *error = WinError("ConvertSidToStringSid failed", GetLastError());
    return false;
  }
  const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr,
                                    nullptr);
  sid->assign(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1)
    WideCharToMultiByte(CP_UTF8, 0, text, -1, &(*sid)[0], n, nullptr, nullptr);
  LocalFree(text);
  return true;
}

}  // namespace

bool CurrentUserSidString(std::string* sid, std::string* error) {
  return TokenUserSid(sid, error);
}

bool UserPipeName(const std::string& instance, std::wstring* name,
                  std::string* error) {
  std::string sid;
  if (!TokenUserSid(&sid, error)) return false;
  std::wstring wide(sid.begin(), sid.end());
  *name = ipc::kPipePrefix + wide;
  if (!instance.empty()) *name += L"-" + std::wstring(instance.begin(), instance.end());
  return true;
}

bool UserMutexName(const std::string& instance, std::wstring* name,
                   std::string* error) {
  std::string sid;
  if (!TokenUserSid(&sid, error)) return false;
  std::wstring wide(sid.begin(), sid.end());
  *name = ipc::kMutexPrefix + wide;
  if (!instance.empty()) *name += L"." + std::wstring(instance.begin(), instance.end());
  return true;
}

bool CurrentUserPipeName(std::wstring* name, std::string* error) {
  return UserPipeName(std::string(), name, error);
}

bool CurrentUserMutexName(std::wstring* name, std::string* error) {
  return UserMutexName(std::string(), name, error);
}

std::string AbsoluteProfilePath(const std::string& path) {
  if (path.empty()) return {};
  const std::wstring wide = Utf8ToWide(path);
  std::vector<wchar_t> buffer(32768);
  const DWORD n = GetFullPathNameW(wide.c_str(), 32768, buffer.data(), nullptr);
  if (n == 0 || n >= 32768) return {};
  std::wstring full(buffer.data(), n);
  while (full.size() > 3 && full.back() == L'\\') full.pop_back();
  return WideToUtf8(full);
}

namespace {

std::string CanonicalPath(const std::string& path) {
  // Lexical normalization keeps the identity stable while the target is
  // absent between the restore's two directory renames.
  std::string value = AbsoluteProfilePath(path);
  for (char& c : value) {
    if (c == '/') c = '\\';
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  while (!value.empty() && value.back() == '\\') value.pop_back();
  return value;
}

uint64_t Fnv1a64(const std::string& text) {
  uint64_t hash = 1469598103934665603ull;
  for (unsigned char c : text) {
    hash ^= c;
    hash *= 1099511628211ull;
  }
  return hash;
}

std::string EnvValue(const char* name) {
  char buf[32768]{};
  const DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
  return (n > 0 && n < sizeof(buf)) ? std::string(buf) : std::string();
}

}  // namespace

bool SameProfilePath(const std::string& left, const std::string& right) {
  const std::string path = CanonicalPath(left);
  return !path.empty() && path == CanonicalPath(right);
}

bool ProfileInstanceForUserDir(const std::string& user_dir,
                               std::string* instance, std::string* error) {
  if (!instance) {
    if (error) *error = "instance output is null";
    return false;
  }
  instance->clear();
  if (user_dir.empty()) return true;
  const std::string local = EnvValue("LOCALAPPDATA");
  if (local.empty()) {
    if (error) *error = "LOCALAPPDATA is not set";
    return false;
  }
  const std::string default_root = CanonicalPath(local + "\\AutoIME\\rime");
  const std::string canonical = CanonicalPath(user_dir);
  if (canonical.empty()) {
    if (error) *error = "cannot resolve the profile path";
    return false;
  }
  if (canonical == default_root) return true;  // default profile
  char suffix[32];
  std::snprintf(suffix, sizeof(suffix), "profile-%08llx",
                static_cast<unsigned long long>(Fnv1a64(canonical) & 0xffffffffull));
  *instance = suffix;
  return true;
}

EngineClient::~EngineClient() { Close(); }

void EngineClient::Close() {
  capabilities_ = 0;
  if (pipe_ != INVALID_HANDLE_VALUE) {
    CloseHandle(pipe_);
    pipe_ = INVALID_HANDLE_VALUE;
  }
}

bool EngineClient::Connect(std::string* error, int timeout_ms,
                           const std::wstring& pipe_name) {
  Close();
  std::wstring name = pipe_name;
  if (name.empty() && !CurrentUserPipeName(&name, error)) return false;
  const DWORD deadline = GetTickCount() + static_cast<DWORD>(timeout_ms);
  for (;;) {
    const DWORD remaining =
        deadline > GetTickCount() ? deadline - GetTickCount() : 0;
    if (!WaitNamedPipeW(name.c_str(), remaining > 0 ? remaining : 1)) {
      if (GetTickCount() >= deadline) {
        *error = WinError("WaitNamedPipe timed out", GetLastError());
        return false;
      }
      Sleep(20);
      continue;
    }
    HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                              nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
      if (GetTickCount() >= deadline) {
        *error = WinError("CreateFile on engine pipe failed", GetLastError());
        return false;
      }
      Sleep(20);
      continue;
    }
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr)) {
      *error = WinError("SetNamedPipeHandleState failed", GetLastError());
      CloseHandle(pipe);
      return false;
    }
    pipe_ = pipe;
    return true;
  }
}

bool EngineClient::Transact(ipc::Op op, uint64_t session,
                            const std::string& payload, std::string* reply,
                            std::string* error) {
  if (pipe_ == INVALID_HANDLE_VALUE) {
    *error = "engine not connected";
    return false;
  }
  if (payload.size() > ipc::kMaxPayload) {
    *error = "request payload too large";
    return false;
  }
  ipc::Header header{};
  header.magic = ipc::kMagic;
  header.version = ipc::kProtocolVersion;
  header.op = static_cast<uint16_t>(op);
  header.payload_len = static_cast<uint32_t>(payload.size());
  header.session = session;
  std::string message(reinterpret_cast<const char*>(&header), sizeof(header));
  message += payload;
  DWORD written = 0;
  if (!WriteFile(pipe_, message.data(), static_cast<DWORD>(message.size()),
                 &written, nullptr) ||
      written != message.size()) {
    *error = WinError("engine pipe write failed", GetLastError());
    Close();
    return false;
  }
  std::vector<char> buffer(ipc::kMaxPayload);
  DWORD read = 0;
  if (!ReadFile(pipe_, buffer.data(), static_cast<DWORD>(buffer.size()), &read,
                nullptr)) {
    *error = WinError("engine pipe read failed", GetLastError());
    Close();
    return false;
  }
  if (read < sizeof(ipc::Header)) {
    *error = "engine reply too short";
    Close();
    return false;
  }
  ipc::Header reply_header{};
  std::memcpy(&reply_header, buffer.data(), sizeof(reply_header));
  if (reply_header.magic != ipc::kMagic ||
      reply_header.version != ipc::kProtocolVersion) {
    *error = "engine reply has an incompatible protocol";
    Close();
    return false;
  }
  if (read != sizeof(ipc::Header) + reply_header.payload_len) {
    *error = "engine reply length mismatch";
    Close();
    return false;
  }
  reply->assign(buffer.data() + sizeof(ipc::Header), reply_header.payload_len);
  return true;
}

bool EngineClient::Hello(std::string* error) {
  ipc::Writer out;
  out.U32(GetCurrentProcessId());
  std::string reply;
  if (!Transact(ipc::Op::kHello, 0, out.data(), &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  std::string version, resources, user_dir;
  if (!in.I32(&ok) || !in.Str(&version) || !in.Str(&resources) ||
      !in.Str(&user_dir)) {
    *error = "malformed hello reply";
    return false;
  }
  if (ok == 0) {
    *error = "engine rejected the client protocol version";
    Close();
    return false;
  }
  engine_version_ = version;
  resources_version_ = resources;
  user_data_dir_ = user_dir;
  capabilities_ = 0;
  in.U32(&capabilities_);  // The optional tail is absent on older owners.
  server_protocol_ = ipc::kProtocolVersion;
  return true;
}

bool EngineClient::ApplyPhrases(const std::string& request_path,
                                const std::string& profile,
                                bool requires_dictionary_apply,
                                deployment::PhraseResult* result,
                                std::string* error) {
  if ((capabilities_ & ipc::kCapabilityPhraseApply) == 0) {
    *error = "restart the input engine to enable phrase updates";
    return false;
  }
  if (requires_dictionary_apply &&
      (capabilities_ & ipc::kCapabilityDictionaryApply) == 0) {
    *error = "restart the input engine to enable this dictionary request";
    return false;
  }
  ipc::Writer out;
  out.Str(request_path);
  out.Str(profile);
  std::string reply;
  if (!Transact(ipc::Op::kPhraseApply, 0, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t code = 0;
  uint8_t conflict = 0, busy = 0, rolled_back = 0, recovered = 0;
  if (!in.I32(&code) || !in.U8(&conflict) || !in.U8(&busy) ||
      !in.U8(&rolled_back) || !in.U8(&recovered) ||
      !in.Str(&result->before_version) || !in.Str(&result->after_version) ||
      !in.Str(&result->detail)) {
    *error = "malformed phrase transaction reply";
    return false;
  }
  result->code = code;
  result->conflict = conflict != 0;
  result->busy = busy != 0;
  result->rolled_back = rolled_back != 0;
  result->recovered = recovered != 0;
  return true;
}

bool EngineClient::CreateSession(uint64_t* session, std::string* error) {
  std::string reply;
  if (!Transact(ipc::Op::kCreateSession, 0, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint64_t created = 0;
  if (!in.I32(&ok) || !in.U64(&created)) {
    *error = "malformed create-session reply";
    return false;
  }
  if (ok == 0 || created == 0) {
    *error = "engine could not create a session";
    return false;
  }
  *session = created;
  return true;
}

bool EngineClient::DestroySession(uint64_t session, std::string* error) {
  std::string reply;
  return Transact(ipc::Op::kDestroySession, session, std::string(), &reply,
                  error);
}

bool EngineClient::Key(uint64_t session, int keysym, int modifiers,
                       bool* consumed, std::string* error) {
  ipc::Writer out;
  out.I32(keysym);
  out.I32(modifiers);
  std::string reply;
  if (!Transact(ipc::Op::kKey, session, out.data(), &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t value = 0;
  uint8_t session_ok = 0;
  if (!in.I32(&value) || !in.U8(&session_ok)) {
    *error = "malformed key reply";
    return false;
  }
  if (session_ok == 0) {
    *error = "engine session no longer exists";
    return false;
  }
  *consumed = value != 0;
  return true;
}

bool EngineClient::Context(uint64_t session, RemoteSnapshot* snapshot,
                           std::string* error) {
  std::string reply;
  if (!Transact(ipc::Op::kContext, session, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  uint8_t flags = 0;
  uint32_t count = 0;
  if (!in.U64(&snapshot->version) || !in.U8(&flags) ||
      !in.WStr(&snapshot->preedit_utf16) || !in.I32(&snapshot->preedit_cursor) ||
      !in.I32(&snapshot->preedit_sel_start) ||
      !in.I32(&snapshot->preedit_sel_end) || !in.I32(&snapshot->highlighted) ||
      !in.I32(&snapshot->page_no) || !in.Str(&snapshot->select_keys) ||
      !in.Str(&snapshot->commit_preview_utf8) ||
      !in.I32(&snapshot->segment_prefix_end) || !in.U32(&count)) {
    *error = "malformed context reply";
    return false;
  }
  snapshot->is_composing = (flags & ipc::kSnapComposing) != 0;
  snapshot->is_last_page = (flags & ipc::kSnapLastPage) != 0;
  snapshot->segment_available = (flags & ipc::kSnapSegmentAvailable) != 0;
  snapshot->segment_local = (flags & ipc::kSnapSegmentLocal) != 0;
  snapshot->can_forget_highlighted = (flags & ipc::kSnapCanForget) != 0;
  snapshot->session_ok = (flags & ipc::kSnapSessionOk) != 0;
  if (!snapshot->session_ok) {
    *error = "engine session no longer exists";
    return false;
  }
  snapshot->candidates.clear();
  snapshot->labels.clear();
  snapshot->comments.clear();
  for (uint32_t i = 0; i < count; ++i) {
    std::wstring candidate, label, comment;
    if (!in.WStr(&candidate) || !in.WStr(&label) || !in.WStr(&comment)) {
      *error = "malformed candidate list in reply";
      return false;
    }
    snapshot->candidates.push_back(std::move(candidate));
    snapshot->labels.push_back(std::move(label));
    snapshot->comments.push_back(std::move(comment));
  }
  if (count == 0) {
    // Keep the pre-edit text consistent even when the page is empty.
    snapshot->highlighted = 0;
  }
  return true;
}

bool EngineClient::Status(uint64_t session, bool* ascii_mode, bool* disabled,
                          std::string* error) {
  std::string reply;
  if (!Transact(ipc::Op::kStatus, session, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ascii = 0;
  int32_t disabled_flag = 0;
  if (!in.I32(&ascii) || !in.I32(&disabled_flag)) {
    *error = "malformed status reply";
    return false;
  }
  *ascii_mode = ascii != 0;
  *disabled = disabled_flag != 0;
  return true;
}

bool EngineClient::SetOption(uint64_t session, const std::string& name,
                             bool value, bool* applied, std::string* error) {
  ipc::Writer out;
  out.Str(name);
  out.I32(value ? 1 : 0);
  std::string reply;
  if (!Transact(ipc::Op::kSetOption, session, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  if (!in.I32(&ok)) {
    *error = "malformed set-option reply";
    return false;
  }
  // P004-F10: the owner answers with the engine's own result.
  if (applied) *applied = ok != 0;
  return true;
}

bool EngineClient::Select(uint64_t session, int page_index, bool* selected,
                          std::string* error, uint64_t version, bool require_complete) {
  ipc::Writer out;
  out.I32(page_index);
  out.U64(version);
  std::string reply;
  const auto op = require_complete ? ipc::Op::kSelectCompleteCandidate : ipc::Op::kSelect;
  if (!Transact(op, session, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t value = 0;
  if (!in.I32(&value)) {
    *error = "malformed select reply";
    return false;
  }
  *selected = value != 0;
  return true;
}

bool EngineClient::ToggleSegment(uint64_t session, uint64_t version, bool* toggled,
                                 std::string* error) {
  ipc::Writer out;
  out.U64(version);
  std::string reply;
  if (!Transact(ipc::Op::kToggleSegment, session, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t value = 0;
  if (!in.I32(&value)) {
    *error = "malformed segment reply";
    return false;
  }
  *toggled = value != 0;
  return true;
}

bool EngineClient::Commit(uint64_t session, std::string* text_utf8,
                          bool* has_commit, std::string* error, uint64_t* token) {
  std::string reply;
  if (!Transact(ipc::Op::kCommit, session, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t has = 0;
  uint64_t commit_token = 0;
  std::string text;
  if (!in.I32(&has) || !in.Str(&text) || !in.U64(&commit_token)) {
    *error = "malformed commit reply";
    return false;
  }
  *has_commit = has != 0;
  if (token) *token = commit_token;
  *text_utf8 = std::move(text);
  return true;
}

bool EngineClient::Clear(uint64_t session, std::string* error) {
  std::string reply;
  return Transact(ipc::Op::kClear, session, std::string(), &reply, error);
}

bool EngineClient::Confirm(uint64_t session, std::string* error,
                           uint64_t token, bool accepted) {
  ipc::Writer out;
  out.U64(token);
  out.U8(accepted ? 1 : 0);
  std::string reply;
  if (!Transact(ipc::Op::kConfirm, session, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  if (!in.I32(&ok)) {
    *error = "malformed confirm reply";
    return false;
  }
  return ok != 0;
}

bool EngineClient::ForgetLearnedCandidate(uint64_t session, uint64_t version,
                                          int index, bool* forgotten,
                                          std::string* error) {
  ipc::Writer out;
  out.U64(version);
  out.I32(index);
  std::string reply;
  if (!Transact(ipc::Op::kForgetLearnedCandidate, session, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  if (!in.I32(&ok)) {
    *error = "malformed forget learned candidate reply";
    return false;
  }
  *forgotten = ok != 0;
  return true;
}

bool EngineClient::Forget(uint64_t session, const std::string& code,
                          const std::string& text_utf8, std::string* error) {
  ipc::Writer out;
  out.Str(code);
  out.Str(text_utf8);
  std::string reply;
  if (!Transact(ipc::Op::kForget, session, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  if (!in.I32(&ok)) {
    *error = "malformed forget reply";
    return false;
  }
  return ok != 0;
}

bool EngineClient::Ping(uint64_t* server_ms, std::string* error) {
  std::string reply;
  if (!Transact(ipc::Op::kPing, 0, std::string(), &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  uint64_t tick = 0;
  if (!in.U64(&tick)) {
    *error = "malformed ping reply";
    return false;
  }
  *server_ms = tick;
  return true;
}

bool EngineClient::Shutdown(std::string* error) {
  std::string reply;
  const bool ok = Transact(ipc::Op::kShutdown, 0, std::string(), &reply, error);
  Close();
  return ok;
}

bool EngineClient::ProfileBusy(bool* busy, std::string* error) {
  if (busy) *busy = true;
  std::string reply;
  if (!Transact(ipc::Op::kProfileBusy, 0, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t value = 1;
  if (!in.I32(&value)) {
    if (error) *error = "malformed profile busy reply";
    return false;
  }
  if (busy) *busy = value != 0;
  return true;
}

bool EngineClient::Deploy(const std::string& resources_dir,
                          const std::string& user_data_dir,
                          DeployResult* result, std::string* error) {
  ipc::Writer out;
  out.Str(resources_dir);
  out.Str(user_data_dir);
  std::string reply;
  if (!Transact(ipc::Op::kDeploy, 0, out.data(), &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0, fallback = 0, disabled = 0;
  if (!in.I32(&ok) || !in.I32(&fallback) || !in.I32(&disabled) ||
      !in.Str(&result->schema) || !in.Str(&result->version) ||
      !in.Str(&result->detail) || !in.Str(&result->error)) {
    *error = "malformed deploy reply";
    return false;
  }
  result->ok = ok != 0;
  result->fallback = fallback != 0;
  result->disabled = disabled != 0;
  return true;
}

bool EngineClient::LookupOffline(LookupKind kind, const std::string& code,
                                 uint32_t page, std::vector<std::wstring>* items,
                                 bool* more) {
  items->clear();
  *more = false;
  if (!(capabilities_ & ipc::kCapabilityOfflineLookup) ||
      !IsOfflineLookupCode(kind, code))
    return false;
  ipc::Writer out;
  out.U8(static_cast<uint8_t>(kind));
  out.Str(code);
  out.U32(page);
  std::string reply, error;
  if (!Transact(ipc::Op::kLookupOffline, 0, out.data(), &reply, &error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  uint8_t ok = 0, has_more = 0;
  uint32_t count = 0;
  if (!in.U8(&ok) || ok != 1 || !in.U8(&has_more) || has_more > 1 ||
      !in.U32(&count) || count > kOfflineLookupPageSize ||
      (has_more && count != kOfflineLookupPageSize))
    return false;
  std::vector<std::wstring> results;
  for (uint32_t i = 0; i < count; ++i) {
    std::wstring item;
    if (!in.WStr(&item) || item.empty()) return false;
    results.push_back(std::move(item));
  }
  if (in.remaining() != 0) return false;
  *items = std::move(results);
  *more = has_more != 0;
  return true;
}

bool EngineClient::ReadAiCandidate(uint64_t session, uint64_t version,
                                   int highlighted,
                                   const std::wstring& expected_text,
                                   AiCandidateRead* out, std::string* error) {
  if (!out) return false;
  *out = AiCandidateRead{};
  if (!(capabilities_ & ipc::kCapabilityAiCandidateRead)) {
    out->status = AiCandidateStatus::kUnsupported;
    return true;
  }
  ipc::Writer request;
  request.U64(version);
  request.I32(highlighted);
  request.WStr(expected_text);
  std::string reply;
  if (!Transact(ipc::Op::kReadAiCandidate, session, request.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t status = 0, hl = -1, page_no = 0, learned = -1;
  uint64_t reply_version = 0;
  std::wstring text;
  std::string reading;
  if (!in.I32(&status) || status < 0 || status > 4 || !in.U64(&reply_version) ||
      !in.I32(&hl) || !in.I32(&page_no) || !in.WStr(&text) ||
      !in.I32(&learned) || !in.Str(&reading) || in.remaining() != 0) {
    if (error) *error = "malformed ai candidate reply";
    return false;
  }
  out->status = static_cast<AiCandidateStatus>(status);
  out->version = reply_version;
  out->highlighted = hl;
  out->page_no = page_no;
  out->text = std::move(text);
  out->learned_count = learned;
  out->reading = std::move(reading);
  return true;
}

bool EngineClient::EnglishCandidates(const std::string& prefix, uint32_t page,
                                     std::vector<std::wstring>* words, bool* more,
                                     std::string* error, uint64_t* revision,
                                     std::vector<uint8_t>* sources) {
  if (revision) *revision = 0;
  if (sources) sources->clear();
  if (!(capabilities_ & ipc::kCapabilityEnglishCandidates)) return false;
  ipc::Writer out;
  out.Str(prefix);
  out.U32(page);
  std::string reply;
  if (sources && revision && programming_vocabulary_supported()) out.U8(1);
  if (!Transact(ipc::Op::kEnglishCandidates, 0, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  uint8_t has_more = 0;
  uint32_t count = 0;
  std::vector<std::wstring> result;
  if (!in.U8(&has_more) || !in.U32(&count) || count > kEnglishPageSize)
    return false;
  const uint32_t expected_count = count;
  while (count--) {
    std::wstring word;
    if (!in.WStr(&word) || word.empty()) return false;
    result.push_back(std::move(word));
  }
  // PLAN-029 appends the profile revision. An older owner ends the reply here;
  // the caller then has no revision and will keep legacy matching only.
  uint64_t reported_revision = 0;
  const bool has_extended_reply = in.U64(&reported_revision);
  if (revision) *revision = reported_revision;
  if (has_extended_reply && sources && result.size() == expected_count) {
    for (size_t i = 0; i < result.size(); ++i) {
      uint8_t source = 0;
      if (!in.U8(&source) || source > 1) {
        result.clear();
        if (error) *error = "malformed English candidate source";
        return false;
      }
      sources->push_back(source);
    }
  }
  *words = std::move(result);
  *more = has_more != 0;
  return true;
}

bool EngineClient::VocabularyObserve(const std::string& word, uint64_t event_id,
                                     VocabularyObservation* out,
                                     std::string* error) {
  if (out) *out = VocabularyObservation{};
  if (!(capabilities_ & ipc::kCapabilityProgrammingVocabulary)) return false;
  ipc::Writer request;
  request.U64(event_id);
  request.Str(word);
  std::string reply;
  if (!Transact(ipc::Op::kVocabularyObserve, 0, request.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint8_t accepted = 0, duplicate = 0, pending = 0, persisted = 0;
  VocabularyObservation parsed;
  if (!in.I32(&ok) || !in.U8(&accepted) || !in.U8(&duplicate) ||
      !in.U8(&pending) || !in.U8(&persisted) || !in.U32(&parsed.typed) ||
      !in.U32(&parsed.selected) || !in.U64(&parsed.revision) ||
      !in.Str(&parsed.detail) || in.remaining() != 0) {
    if (error) *error = "malformed vocabulary-observe reply";
    return false;
  }
  parsed.ok = ok != 0;
  parsed.accepted = accepted != 0;
  parsed.duplicate = duplicate != 0;
  parsed.pending = pending != 0;
  parsed.persisted = persisted != 0;
  if (out) *out = std::move(parsed);
  return true;
}

bool EngineClient::VocabularyQuery(const std::string& prefix, uint32_t page,
                                   VocabularyQueryResult* out,
                                   std::string* error) {
  if (out) *out = VocabularyQueryResult{};
  if (!(capabilities_ & ipc::kCapabilityProgrammingVocabulary)) return false;
  ipc::Writer request;
  request.Str(prefix);
  request.U32(page);
  std::string reply;
  if (!Transact(ipc::Op::kVocabularyQuery, 0, request.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint8_t enabled = 0, more = 0;
  VocabularyQueryResult parsed;
  uint32_t count = 0;
  uint32_t total = 0;
  if (!in.I32(&ok) || !in.U8(&enabled) || !in.U8(&more) ||
      !in.U64(&parsed.revision) || !in.U32(&total) ||
      !in.U32(&count) || count > kProgrammingVocabularyPageSize) {
    if (error) *error = "malformed vocabulary-query header";
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    ProgrammingVocabularyCandidate item;
    uint8_t literal = 0;
    uint64_t score = 0;
    if (!in.Str(&item.text) || !in.U32(&item.typed) ||
        !in.U32(&item.selected) || !in.U64(&score) || !in.U8(&literal) ||
        !IsProgrammingVocabularyPrefix(prefix) || literal > 1) {
      if (error) *error = "malformed vocabulary-query item";
      return false;
    }
    item.score = score;
    item.literal = literal != 0;
    parsed.items.push_back(std::move(item));
  }
  if (in.remaining() != 0) {
    if (error) *error = "trailing vocabulary-query data";
    return false;
  }
  parsed.ok = ok != 0;
  parsed.enabled = enabled != 0;
  parsed.more = more != 0;
  parsed.total = total;
  if (out) *out = std::move(parsed);
  return true;
}

bool EngineClient::VocabularyConfirm(const std::string& word,
                                     const std::string& query,
                                     uint64_t revision,
                                     uint64_t confirmation_id,
                                     VocabularyConfirmation* out,
                                     std::string* error) {
  if (out) *out = VocabularyConfirmation{};
  if (!(capabilities_ & ipc::kCapabilityProgrammingVocabulary)) return false;
  ipc::Writer request;
  request.Str(word);
  request.Str(query);
  request.U64(revision);
  request.U64(confirmation_id);
  std::string reply;
  if (!Transact(ipc::Op::kVocabularyConfirm, 0, request.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint8_t counted = 0, stale = 0, duplicate = 0;
  VocabularyConfirmation parsed;
  if (!in.I32(&ok) || !in.U8(&counted) || !in.U8(&stale) ||
      !in.U8(&duplicate) || !in.U32(&parsed.typed) ||
      !in.U32(&parsed.selected) || !in.U64(&parsed.revision) ||
      !in.Str(&parsed.detail) || in.remaining() != 0) {
    if (error) *error = "malformed vocabulary-confirm reply";
    return false;
  }
  parsed.ok = ok != 0;
  parsed.counted = counted != 0;
  parsed.stale = stale != 0;
  parsed.duplicate = duplicate != 0;
  if (out) *out = std::move(parsed);
  return true;
}

bool EngineClient::VocabularyForget(const std::string& word, bool* removed,
                                    uint64_t* revision, std::string* detail,
                                    std::string* error) {
  if (removed) *removed = false;
  if (revision) *revision = 0;
  if (!(capabilities_ & ipc::kCapabilityProgrammingVocabulary)) return false;
  ipc::Writer request;
  request.Str(word);
  std::string reply;
  if (!Transact(ipc::Op::kVocabularyForget, 0, request.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint8_t gone = 0;
  uint64_t rev = 0;
  std::string reason;
  if (!in.I32(&ok) || !in.U8(&gone) || !in.U64(&rev) || !in.Str(&reason) ||
      in.remaining() != 0)
    return false;
  if (removed) *removed = gone != 0;
  if (revision) *revision = rev;
  if (detail) *detail = reason;
  return ok != 0;
}

bool EngineClient::VocabularyClear(uint64_t* revision, std::string* detail,
                                   std::string* error) {
  if (revision) *revision = 0;
  if (!(capabilities_ & ipc::kCapabilityProgrammingVocabulary)) return false;
  std::string reply;
  if (!Transact(ipc::Op::kVocabularyClear, 0, {}, &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint64_t rev = 0;
  std::string reason;
  if (!in.I32(&ok) || !in.U64(&rev) || !in.Str(&reason) ||
      in.remaining() != 0)
    return false;
  if (revision) *revision = rev;
  if (detail) *detail = reason;
  return ok != 0;
}

bool EngineClient::VocabularyList(std::vector<ProgrammingVocabularyWord>* out,
                                  uint64_t* revision, std::string* detail,
                                  std::string* error) {
  if (out) out->clear();
  if (revision) *revision = 0;
  if (!(capabilities_ & ipc::kCapabilityProgrammingVocabulary)) return false;
  std::string reply;
  if (!Transact(ipc::Op::kVocabularyList, 0, {}, &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint64_t rev = 0;
  uint32_t count = 0;
  if (!in.I32(&ok) || !in.U64(&rev) || !in.U32(&count) ||
      count > kProgrammingVocabularyMaxStored)
    return false;
  std::vector<ProgrammingVocabularyWord> rows;
  for (uint32_t i = 0; i < count; ++i) {
    ProgrammingVocabularyWord row;
    if (!in.Str(&row.text) || !in.U32(&row.typed) || !in.U32(&row.selected))
      return false;
    rows.push_back(std::move(row));
  }
  if (in.remaining() != 0) return false;
  if (revision) *revision = rev;
  if (out) *out = std::move(rows);
  if (!ok && detail) *detail = "无法读取个人编程词汇";
  return ok != 0;
}

bool EngineClient::SetEmojiFavorite(const std::string& id, bool add, std::string* saved) {
  ipc::Writer request;
  request.Str(id);
  request.U8(add ? 1 : 0);
  std::string reply, error;
  if (!Transact(ipc::Op::kEmojiFavorite, 0, request.data(), &reply, &error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  return in.I32(&ok) && ok != 0 && in.Str(saved);
}

bool EngineClient::OpenUi(int kind, std::string* error) {
  if (kind == 3 && !(capabilities_ & ipc::kCapabilityEnglishCandidates)) {
    *error = "installed owner has no English phrase manager";
    return false;
  }
  // Only a chosen dialog command hands foreground permission to the owner.
  // Opening or dismissing the TSF menu does not use this request.
  ULONG owner = 0;
  if (GetNamedPipeServerProcessId(pipe_, &owner)) AllowSetForegroundWindow(owner);
  ipc::Writer out;
  out.I32(kind);
  std::string reply;
  if (!Transact(ipc::Op::kOpenUi, 0, out.data(), &reply, error)) return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  if (!in.I32(&ok)) {
    if (error) *error = "malformed open-ui reply";
    return false;
  }
  return ok != 0;
}

bool EngineClient::PersonalAdd(const std::string& text, const std::string& reading,
                               bool* already_present, std::string* detail,
                               std::string* error) {
  ipc::Writer out;
  out.Str(text);
  out.Str(reading);
  std::string reply;
  if (!Transact(ipc::Op::kPersonalAdd, 0, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  int32_t already = 0;
  if (!in.I32(&ok) || !in.I32(&already) || !in.Str(detail)) {
    if (error) *error = "malformed personal-add reply";
    return false;
  }
  if (already_present) *already_present = already != 0;
  return ok != 0;
}

bool EngineClient::PersonalDelete(const std::string& text,
                                  const std::string& reading, int* removed,
                                  std::string* detail, std::string* error) {
  ipc::Writer out;
  out.Str(text);
  out.Str(reading);
  std::string reply;
  if (!Transact(ipc::Op::kPersonalDelete, 0, out.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  int32_t count = 0;
  if (!in.I32(&ok) || !in.I32(&count) || !in.Str(detail)) {
    if (error) *error = "malformed personal-delete reply";
    return false;
  }
  if (removed) *removed = count;
  return ok != 0;
}

bool EngineClient::PersonalList(std::vector<PersonalRecord>* out,
                                std::string* error) {
  std::string reply;
  if (!Transact(ipc::Op::kPersonalList, 0, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  uint32_t count = 0;
  if (!in.I32(&ok)) {
    if (error) *error = "malformed personal-list reply";
    return false;
  }
  if (ok == 0) {
    // P003-F12: the owner could not load the table; the reason follows.
    std::string reason;
    if (!in.Str(&reason)) reason = "personal lexicon could not be loaded";
    if (error) *error = reason;
    return false;
  }
  if (!in.U32(&count)) {
    if (error) *error = "malformed personal-list reply";
    return false;
  }
  std::vector<PersonalRecord> records;
  for (uint32_t i = 0; i < count; ++i) {
    PersonalRecord record;
    if (!in.Str(&record.text) || !in.Str(&record.reading)) {
      if (error) *error = "malformed personal-list record";
      return false;
    }
    records.push_back(record);
  }
  if (out) *out = std::move(records);
  return ok != 0;
}

bool EngineClient::ToggleProgrammerMode(std::string* error) {
  std::string reply;
  if (!Transact(ipc::Op::kToggleProgrammerMode, 0, {}, &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  return in.I32(&ok) && ok != 0;
}

bool EngineClient::SettingsGet(SettingsSnapshot* out, std::string* error,
                               uint64_t session) {
  std::string reply;
  if (!Transact(ipc::Op::kSettingsGet, session, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0;
  int32_t traditional = 0, full_width = 0, ascii_punct = 0, programmer = 0;
  uint32_t generation = 0;
  if (!in.I32(&ok) || !in.I32(&traditional) || !in.I32(&full_width) ||
      !in.I32(&ascii_punct) || !in.I32(&programmer) || !in.U32(&generation)) {
    if (error) *error = "malformed settings reply";
    return false;
  }
  // Appended by the PLAN-004 repair (F3/F7/F10); an owner of the previous
  // build ends the reply after `generation`.
  uint32_t pending_sessions = 0;
  int32_t known = 0, effective_traditional = 0, effective_full_width = 0,
          effective_ascii_punct = 0;
  uint32_t applied_generation = 0;
  const bool extended =
      in.U32(&pending_sessions) && in.I32(&known) &&
      in.I32(&effective_traditional) && in.I32(&effective_full_width) &&
      in.I32(&effective_ascii_punct) && in.U32(&applied_generation);
  if (out) {
    out->traditional = traditional != 0;
    out->full_width = full_width != 0;
    out->ascii_punct = ascii_punct != 0;
    out->programmer_mode = programmer != 0;
    out->generation = generation;
    out->pending_sessions = pending_sessions;
    out->effective_known = extended && known != 0;
    out->effective_traditional = effective_traditional != 0;
    out->effective_full_width = effective_full_width != 0;
    out->effective_ascii_punct = effective_ascii_punct != 0;
  out->applied_generation = applied_generation;
    out->programming_vocabulary_learning = false;
    int32_t learning = 0;
    if (in.I32(&learning)) out->programming_vocabulary_learning = learning != 0;
  }
  return ok != 0;
}

bool EngineClient::SettingsSet(const SettingsSnapshot& in, std::string* detail,
                               uint32_t* generation, std::string* error,
                               uint32_t* pending_sessions) {
  ipc::Writer out;
  out.I32(in.traditional ? 1 : 0);
  out.I32(in.full_width ? 1 : 0);
  out.I32(in.ascii_punct ? 1 : 0);
  out.I32(in.programmer_mode ? 1 : 0);
  if (capabilities_ & ipc::kCapabilityProgrammingVocabulary)
    out.I32(in.programming_vocabulary_learning ? 1 : 0);
  std::string reply;
  if (!Transact(ipc::Op::kSettingsSet, 0, out.data(), &reply, error))
    return false;
  int32_t ok = 0;
  uint32_t generation_value = 0;
  ipc::Reader parse(reply.data(), reply.size());
  if (!parse.I32(&ok) || !parse.Str(detail) || !parse.U32(&generation_value)) {
    if (error) *error = "malformed settings-set reply";
    return false;
  }
  // Appended by the PLAN-004 repair (F7); absent from a previous owner.
  uint32_t reported_pending = 0;
  const uint32_t pending_value =
      parse.U32(&reported_pending) ? reported_pending : 0;
  if (generation) *generation = generation_value;
  if (pending_sessions) *pending_sessions = pending_value;
  return ok != 0;
}

}  // namespace autoime

namespace autoime {

bool EngineClient::NeuralContext(uint64_t session, uint8_t clear,
                                 const std::string& text, bool* ok,
                                 std::string* error) {
  if (!ok) return false;
  *ok = false;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  ipc::Writer w;
  w.U8(clear ? 1 : 0);
  w.Str(text);
  std::string reply;
  if (!Transact(ipc::Op::kNeuralContext, session, w.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t r = 0;
  if (!in.I32(&r) || in.remaining() != 0) {
    if (error) *error = "malformed neural context reply";
    return false;
  }
  *ok = r != 0;
  return true;
}

bool EngineClient::ReadNeuralPool(uint64_t session, NeuralPool* out,
                              std::string* error) {
  if (!out) return false;
  *out = NeuralPool{};
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) {
    out->status = NeuralPoolStatus::kUnsupported;
    return true;
  }
  std::string reply;
  if (!Transact(ipc::Op::kNeuralPool, session, std::string(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  if (!neural_ipc::ReadPoolReply(&in, out)) {
    if (error) *error = "malformed neural pool reply";
    return false;
  }
  return true;
}

bool EngineClient::NeuralSelect(uint64_t session, uint8_t action,
                                const NativeCandidateIdentity& id,
                                NeuralSelectStatus* status,
                                std::string* error) {
  if (!status) return false;
  *status = NeuralSelectStatus::kUnsupported;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  ipc::Writer w;
  w.U8(action);
  w.U64(id.version);
  w.I32(id.abs_index);
  w.I32(id.end_pos);
  w.Str(id.text);
  w.Str(id.reading);
  w.Str(id.genuine_text);
  std::string reply;
  if (!Transact(ipc::Op::kNeuralSelect, session, w.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t st = 0;
  if (!in.I32(&st) || st < 1 || st > 8 || in.remaining() != 0) {
    if (error) *error = "malformed neural select reply";
    return false;
  }
  *status = static_cast<NeuralSelectStatus>(st);
  return true;
}

bool EngineClient::NeuralPinyinMatch(uint64_t session, const std::string& code,
                                     const std::string& text, bool* match,
                                     bool* supported, std::string* error) {
  if (!match || !supported) return false;
  *match = false;
  *supported = false;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  *supported = true;
  ipc::Writer w;
  w.Str(code);
  w.Str(text);
  std::string reply;
  if (!Transact(ipc::Op::kNeuralPinyinMatch, session, w.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t ok = 0, m = 0;
  if (!in.I32(&ok) || !in.I32(&m) || in.remaining() != 0) {
    if (error) *error = "malformed neural pinyin reply";
    return false;
  }
  *supported = ok != 0;
  *match = m != 0;
  return true;
}

bool EngineClient::NeuralRerankRequest(uint64_t session, uint64_t version,
                                       uint64_t client_token,
                                       NeuralRerankStatus* status,
                                       uint64_t* job_id, std::string* error) {
  if (!status || !job_id) return false;
  *status = NeuralRerankStatus::kUnsupported;
  *job_id = 0;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  ipc::Writer w;
  w.U64(version);
  w.U64(client_token);
  std::string reply;
  if (!Transact(ipc::Op::kNeuralRerankRequest, session, w.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t st = 0;
  uint64_t jid = 0;
  if (!in.I32(&st) || !in.U64(&jid) || in.remaining() != 0) {
    if (error) *error = "malformed neural request reply";
    return false;
  }
  *status = static_cast<NeuralRerankStatus>(st);
  *job_id = jid;
  return true;
}

bool EngineClient::NeuralRerankPoll(uint64_t session, uint64_t job_id,
                                    uint64_t expected_version,
                                    NeuralJobResult* out, std::string* error) {
  if (!out) return false;
  *out = NeuralJobResult{};
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) {
    out->status = NeuralRerankStatus::kUnsupported;
    return true;
  }
  ipc::Writer w;
  w.U64(job_id);
  w.U64(expected_version);
  std::string reply;
  if (!Transact(ipc::Op::kNeuralRerankPoll, session, w.data(), &reply, error))
    return false;
  ipc::Reader in(reply.data(), reply.size());
  int32_t st = 0;
  double job_ms = 0.0, score_ms = 0.0;
  std::string detail;
  uint32_t count = 0;
  uint8_t has_sug = 0;
  if (!in.I32(&st) || !in.Double(&job_ms) || !in.Double(&score_ms) ||
      !in.Str(&detail) || !in.U32(&count) || count > 64) {
    if (error) *error = "malformed neural poll header";
    return false;
  }
  out->status = static_cast<NeuralRerankStatus>(st);
  out->job_ms = job_ms;
  out->score_ms = score_ms;
  out->detail = std::move(detail);
  out->job_id = job_id;
  out->view.clear();
  for (uint32_t i = 0; i < count; ++i) {
    NeuralViewCandidate vc;
    if (!neural_ipc::ReadViewItem(&in, &vc)) {
      if (error) *error = "malformed neural view item";
      return false;
    }
    vc.id.version = expected_version;
    out->view.push_back(std::move(vc));
  }
  if (!in.U8(&has_sug) || has_sug > 1) {
    if (error) *error = "malformed neural suggestion flag";
    return false;
  }
  if (has_sug) {
    if (!neural_ipc::ReadViewItem(&in, &out->suggestion)) {
      if (error) *error = "malformed neural suggestion item";
      return false;
    }
    out->suggestion.id.version = expected_version;
    out->has_suggestion = true;
  }
  if (in.remaining() != 0) {
    if (error) *error = "trailing bytes in neural poll reply";
    return false;
  }
  return true;
}

}  // namespace autoime
