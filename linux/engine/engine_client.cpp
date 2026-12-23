// AutoInput Linux - UDS shared-engine client implementation (PLAN-021).
#include "engine_client.h"

#include <chrono>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../../core/neural_ipc.h"
#include "linux_deployment.h"
#include "uds_transport.h"

namespace autoime {
namespace linux_engine {
namespace {

bool SpawnDetached(const std::string& exe, const std::vector<std::string>& args) {
  const pid_t pid = ::fork();
  if (pid < 0) return false;
  if (pid == 0) {
    ::setsid();
    const pid_t grand = ::fork();
    if (grand > 0) _exit(0);
    if (grand < 0) _exit(1);
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, STDIN_FILENO);
      ::dup2(devnull, STDOUT_FILENO);
      ::dup2(devnull, STDERR_FILENO);
      if (devnull > 2) ::close(devnull);
    }
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(exe.c_str()));
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    ::execvp(exe.c_str(), argv.data());
    _exit(127);
  }
  int status = 0;
  ::waitpid(pid, &status, 0);
  return true;
}

}  // namespace

UdsEngineClient::~UdsEngineClient() { Disconnect(); }

void UdsEngineClient::Disconnect() {
  if (fd_ >= 0) {
    ipc::Header h{};
    h.op = static_cast<uint16_t>(ipc::Op::kBye);
    linux_ipc::SendFrame(fd_, h, "");
    ::close(fd_);
    fd_ = -1;
  }
}

bool UdsEngineClient::Connect(std::string* error) {
  Disconnect();
  const std::string rt =
      runtime_dir_.empty() ? linux_deploy::DefaultRuntimeDir() : runtime_dir_;
  const std::string sock = linux_ipc::SocketPath(rt, instance_);
  fd_ = linux_ipc::ConnectSocket(sock, 300);
  if (fd_ < 0) {
    if (error) *error = "cannot connect to " + sock;
    return false;
  }
  if (!Hello(error)) {
    Disconnect();
    return false;
  }
  return true;
}

bool UdsEngineClient::ConnectOrSpawn(const std::vector<std::string>& extra_args,
                                     std::string* error) {
  if (Connect(error)) return true;
  const std::string exe = engine_exe_.empty() ? "autoime-engine" : engine_exe_;
  std::vector<std::string> args = {"--serve"};
  if (!instance_.empty()) {
    args.push_back("--instance");
    args.push_back(instance_);
  }
  if (!runtime_dir_.empty()) {
    args.push_back("--runtime-dir");
    args.push_back(runtime_dir_);
  }
  for (const auto& a : extra_args) args.push_back(a);
  if (!SpawnDetached(exe, args)) {
    if (error) *error = "failed to spawn " + exe;
    return false;
  }
  const std::string rt =
      runtime_dir_.empty() ? linux_deploy::DefaultRuntimeDir() : runtime_dir_;
  const std::string sock = linux_ipc::SocketPath(rt, instance_);
  fd_ = linux_ipc::ConnectSocket(sock, 5000);
  if (fd_ < 0) {
    if (error) *error = "timed out waiting for " + sock;
    return false;
  }
  if (!Hello(error)) {
    Disconnect();
    return false;
  }
  return true;
}

bool UdsEngineClient::Call(ipc::Op req_op, ipc::Op expected_reply,
                           uint64_t session, const std::string& req_payload,
                           std::string* reply_payload, std::string* error) {
  if (fd_ < 0) {
    if (error) *error = "not connected";
    return false;
  }
  ipc::Header req{};
  req.op = static_cast<uint16_t>(req_op);
  req.session = session;
  if (!linux_ipc::SendFrame(fd_, req, req_payload)) {
    ::close(fd_);
    fd_ = -1;
    if (error) *error = "send failed";
    return false;
  }
  ipc::Header rep{};
  if (!linux_ipc::RecvFrame(fd_, &rep, reply_payload)) {
    ::close(fd_);
    fd_ = -1;
    if (error) *error = "recv failed";
    return false;
  }
  if (rep.op != static_cast<uint16_t>(expected_reply)) {
    if (error) *error = "unexpected reply op";
    return false;
  }
  return true;
}

bool UdsEngineClient::Hello(std::string* error) {
  ipc::Writer w;
  w.U32(static_cast<uint32_t>(::getpid()));
  std::string rep;
  if (!Call(ipc::Op::kHello, ipc::Op::kHelloReply, 0, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0;
  if (!r.I32(&ok) || !r.Str(&engine_version_) || !r.Str(&resources_version_)) {
    if (error) *error = "malformed HelloReply";
    return false;
  }
  if (r.remaining() >= 4) r.U32(&capabilities_);
  if (!ok) {
    if (error) *error = "owner rejected Hello";
    return false;
  }
  return true;
}

bool UdsEngineClient::Ping(uint64_t* tick_ms, std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kPing, ipc::Op::kPing, 0, "", &rep, error)) return false;
  ipc::Reader r(rep.data(), rep.size());
  return r.U64(tick_ms);
}

bool UdsEngineClient::Shutdown(std::string* error) {
  std::string rep;
  const bool ok =
      Call(ipc::Op::kShutdown, ipc::Op::kShutdown, 0, "", &rep, error);
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  return ok;
}

bool UdsEngineClient::CreateSession(uint64_t* session, std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kCreateSession, ipc::Op::kCreateSessionReply, 0, "", &rep,
            error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0;
  return r.I32(&ok) && r.U64(session) && ok != 0;
}

bool UdsEngineClient::DestroySession(uint64_t session, std::string* error) {
  std::string rep;
  return Call(ipc::Op::kDestroySession, ipc::Op::kDestroySession, session, "",
              &rep, error);
}

bool UdsEngineClient::ProcessKey(uint64_t session, int keysym, int mods,
                                 bool* consumed, std::string* error) {
  ipc::Writer w;
  w.I32(keysym);
  w.I32(mods);
  std::string rep;
  if (!Call(ipc::Op::kKey, ipc::Op::kKey, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t c = 0;
  if (!r.I32(&c)) return false;
  if (consumed) *consumed = c != 0;
  return true;
}

bool UdsEngineClient::GetContext(uint64_t session, Utf8Snapshot* snapshot,
                                 bool* session_ok, std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kContext, ipc::Op::kContext, session, "", &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  uint8_t flags = 0;
  int32_t cursor = 0, sel_s = 0, sel_e = 0, hl = 0, page = 0, prefix_end = 0;
  uint32_t n = 0;
  uint64_t ver = 0;
  if (!r.U8(&flags) || !r.Str(&snapshot->preedit) || !r.I32(&cursor) ||
      !r.I32(&sel_s) || !r.I32(&sel_e) || !r.I32(&hl) || !r.I32(&page) ||
      !r.Str(&snapshot->select_keys) || !r.U64(&ver) ||
      !r.Str(&snapshot->commit_preview) || !r.I32(&prefix_end) || !r.U32(&n)) {
    return false;
  }
  *session_ok = (flags & ipc::kSnapSessionOk) != 0;
  snapshot->is_composing = (flags & ipc::kSnapComposing) != 0;
  snapshot->is_last_page = (flags & ipc::kSnapLastPage) != 0;
  snapshot->segment_available = (flags & ipc::kSnapSegmentAvailable) != 0;
  snapshot->segment_local = (flags & ipc::kSnapSegmentLocal) != 0;
  snapshot->can_forget_highlighted = (flags & ipc::kSnapCanForget) != 0;
  snapshot->preedit_cursor = cursor;
  snapshot->preedit_sel_start = sel_s;
  snapshot->preedit_sel_end = sel_e;
  snapshot->highlighted = hl;
  snapshot->page_no = page;
  snapshot->version = ver;
  snapshot->segment_prefix_end = prefix_end;
  snapshot->candidates.resize(n);
  snapshot->labels.resize(n);
  snapshot->comments.resize(n);
  for (uint32_t i = 0; i < n; ++i) {
    if (!r.Str(&snapshot->candidates[i]) || !r.Str(&snapshot->labels[i]) ||
        !r.Str(&snapshot->comments[i])) {
      return false;
    }
  }
  return true;
}

bool UdsEngineClient::GetStatus(uint64_t session, EngineStatus* status,
                                std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kStatus, ipc::Op::kStatus, session, "", &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ascii = 0, disabled = 0;
  if (!r.I32(&ascii) || !r.I32(&disabled)) return false;
  status->ascii_mode = ascii != 0;
  status->disabled = disabled != 0;
  return true;
}

bool UdsEngineClient::SetOption(uint64_t session, const std::string& name,
                                bool value, std::string* error) {
  ipc::Writer w;
  w.Str(name);
  w.I32(value ? 1 : 0);
  std::string rep;
  return Call(ipc::Op::kSetOption, ipc::Op::kSetOption, session, w.take(), &rep,
              error);
}

bool UdsEngineClient::Select(uint64_t session, int page_index, uint64_t version,
                             bool require_complete, bool* ok,
                             std::string* error) {
  ipc::Writer w;
  w.I32(page_index);
  w.U64(version);
  const ipc::Op op =
      require_complete ? ipc::Op::kSelectCompleteCandidate : ipc::Op::kSelect;
  std::string rep;
  if (!Call(op, op, session, w.take(), &rep, error)) return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t res = 0;
  if (!r.I32(&res)) return false;
  *ok = res != 0;
  return true;
}

bool UdsEngineClient::Commit(uint64_t session, bool* has_commit,
                             std::string* text_utf8, uint64_t* token,
                             std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kCommit, ipc::Op::kCommit, session, "", &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t has = 0;
  if (!r.I32(&has) || !r.Str(text_utf8) || !r.U64(token)) return false;
  *has_commit = has != 0;
  return true;
}

bool UdsEngineClient::Clear(uint64_t session, std::string* error) {
  std::string rep;
  return Call(ipc::Op::kClear, ipc::Op::kClear, session, "", &rep, error);
}

bool UdsEngineClient::Confirm(uint64_t session, uint64_t token, bool accepted,
                              std::string* error) {
  ipc::Writer w;
  w.U64(token);
  w.U8(accepted ? 1 : 0);
  std::string rep;
  if (!Call(ipc::Op::kConfirm, ipc::Op::kConfirm, session, w.take(), &rep,
            error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0;
  return r.I32(&ok) && ok != 0;
}

bool UdsEngineClient::Forget(uint64_t session, const std::string& code,
                             const std::string& text, std::string* error) {
  ipc::Writer w;
  w.Str(code);
  w.Str(text);
  std::string rep;
  if (!Call(ipc::Op::kForget, ipc::Op::kForget, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0;
  return r.I32(&ok) && ok != 0;
}

bool UdsEngineClient::ToggleSegment(uint64_t session, uint64_t version,
                                    bool* toggled, std::string* error) {
  ipc::Writer w;
  w.U64(version);
  std::string rep;
  if (!Call(ipc::Op::kToggleSegment, ipc::Op::kToggleSegment, session, w.take(),
            &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t res = 0;
  if (!r.I32(&res)) return false;
  *toggled = res != 0;
  return true;
}

bool UdsEngineClient::ForgetLearnedCandidate(uint64_t session, uint64_t version,
                                             int index, bool* forgotten,
                                             std::string* error) {
  ipc::Writer w;
  w.U64(version);
  w.I32(index);
  std::string rep;
  if (!Call(ipc::Op::kForgetLearnedCandidate, ipc::Op::kForgetLearnedCandidate,
            session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t res = 0;
  if (!r.I32(&res)) return false;
  *forgotten = res != 0;
  return true;
}

bool UdsEngineClient::Deploy(const std::string& resources_dir,
                             const std::string& user_dir, bool* ok,
                             bool* fallback, bool* disabled,
                             std::string* schema, std::string* version,
                             std::string* detail, std::string* error) {
  ipc::Writer w;
  w.Str(resources_dir);
  w.Str(user_dir);
  std::string rep;
  if (!Call(ipc::Op::kDeploy, ipc::Op::kDeploy, 0, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok_i = 0, fb_i = 0, dis_i = 0;
  if (!r.I32(&ok_i) || !r.I32(&fb_i) || !r.I32(&dis_i) || !r.Str(schema) ||
      !r.Str(version) || !r.Str(detail) || !r.Str(error)) {
    return false;
  }
  *ok = ok_i != 0;
  *fallback = fb_i != 0;
  *disabled = dis_i != 0;
  return true;
}

bool UdsEngineClient::SettingsGet(UserSettings* out, std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kSettingsGet, ipc::Op::kSettingsGet, 0, "", &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0, trad = 0, full = 0, punct = 0, prog = 0;
  uint32_t gen = 0;
  if (!r.I32(&ok) || !r.I32(&trad) || !r.I32(&full) || !r.I32(&punct) ||
      !r.I32(&prog) || !r.U32(&gen)) {
    return false;
  }
  out->traditional = trad != 0;
  out->full_width = full != 0;
  out->ascii_punct = punct != 0;
  out->programmer_mode = prog != 0;
  out->generation = gen;
  return ok != 0;
}

bool UdsEngineClient::SettingsSet(const UserSettings& in, UserSettings* out,
                                  std::string* error) {
  ipc::Writer w;
  w.I32(in.traditional ? 1 : 0);
  w.I32(in.full_width ? 1 : 0);
  w.I32(in.ascii_punct ? 1 : 0);
  w.I32(in.programmer_mode ? 1 : 0);
  std::string rep;
  if (!Call(ipc::Op::kSettingsSet, ipc::Op::kSettingsSet, 0, w.take(), &rep,
            error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0;
  std::string detail;
  uint32_t gen = 0;
  if (!r.I32(&ok) || !r.Str(&detail) || !r.U32(&gen)) return false;
  if (!ok && error) *error = detail;
  if (out) {
    *out = in;
    out->generation = gen;
  }
  return ok != 0;
}

bool UdsEngineClient::ToggleProgrammerMode(bool* ok, std::string* error) {
  std::string rep;
  if (!Call(ipc::Op::kToggleProgrammerMode, ipc::Op::kToggleProgrammerMode, 0,
            "", &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t res = 0;
  if (!r.I32(&res)) return false;
  *ok = res != 0;
  return true;
}

bool UdsEngineClient::LookupOffline(LookupKind kind, const std::string& code,
                                    uint32_t page, bool* ok, bool* more,
                                    std::vector<std::string>* items,
                                    std::string* error) {
  ipc::Writer w;
  w.U8(static_cast<uint8_t>(kind));
  w.Str(code);
  w.U32(page);
  std::string rep;
  if (!Call(ipc::Op::kLookupOffline, ipc::Op::kLookupOffline, 0, w.take(), &rep,
            error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  uint8_t ok_u = 0, more_u = 0;
  uint32_t count = 0;
  if (!r.U8(&ok_u) || !r.U8(&more_u) || !r.U32(&count)) return false;
  items->resize(count);
  for (uint32_t i = 0; i < count; ++i) {
    if (!r.Str(&(*items)[i])) return false;
  }
  *ok = ok_u != 0;
  *more = more_u != 0;
  return true;
}

}  // namespace linux_engine
}  // namespace autoime

namespace autoime {
namespace linux_engine {

bool UdsEngineClient::NeuralContext(uint64_t session, uint8_t clear,
                                    const std::string& text, bool* ok,
                                    std::string* error) {
  if (!ok) return false;
  *ok = false;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  ipc::Writer w;
  w.U8(clear ? 1 : 0);
  w.Str(text);
  std::string rep;
  if (!Call(ipc::Op::kNeuralContext, ipc::Op::kNeuralContext, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t v = 0;
  if (!r.I32(&v) || r.remaining() != 0) return false;
  *ok = v != 0;
  return true;
}

bool UdsEngineClient::ReadNeuralPool(uint64_t session, autoime::NeuralPool* out,
                                     std::string* error) {
  if (!out) return false;
  *out = autoime::NeuralPool{};
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) {
    out->status = autoime::NeuralPoolStatus::kUnsupported;
    return true;
  }
  std::string rep;
  if (!Call(ipc::Op::kNeuralPool, ipc::Op::kNeuralPool, session, "", &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  if (!neural_ipc::ReadPoolReply(&r, out)) {
    if (error) *error = "malformed linux neural pool reply";
    return false;
  }
  return true;
}

bool UdsEngineClient::NeuralSelect(uint64_t session, uint8_t action,
                                   const autoime::NativeCandidateIdentity& id,
                                   autoime::NeuralSelectStatus* status,
                                   std::string* error) {
  if (!status) return false;
  *status = autoime::NeuralSelectStatus::kUnsupported;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  ipc::Writer w;
  w.U8(action);
  w.U64(id.version);
  w.I32(id.abs_index);
  w.I32(id.end_pos);
  w.Str(id.text);
  w.Str(id.reading);
  w.Str(id.genuine_text);
  std::string rep;
  if (!Call(ipc::Op::kNeuralSelect, ipc::Op::kNeuralSelect, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t st = 0;
  if (!r.I32(&st) || st < 1 || st > 8 || r.remaining() != 0) return false;
  *status = static_cast<autoime::NeuralSelectStatus>(st);
  return true;
}

bool UdsEngineClient::NeuralPinyinMatch(uint64_t session, const std::string& code,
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
  std::string rep;
  if (!Call(ipc::Op::kNeuralPinyinMatch, ipc::Op::kNeuralPinyinMatch, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t ok = 0, m = 0;
  if (!r.I32(&ok) || !r.I32(&m) || r.remaining() != 0) return false;
  *supported = ok != 0;
  *match = m != 0;
  return true;
}

bool UdsEngineClient::NeuralRerankRequest(uint64_t session, uint64_t version,
                                          uint64_t client_token,
                                          autoime::NeuralRerankStatus* status,
                                          uint64_t* job_id, std::string* error) {
  if (!status || !job_id) return false;
  *status = autoime::NeuralRerankStatus::kUnsupported;
  *job_id = 0;
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) return true;
  ipc::Writer w;
  w.U64(version);
  w.U64(client_token);
  std::string rep;
  if (!Call(ipc::Op::kNeuralRerankRequest, ipc::Op::kNeuralRerankRequest, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t st = 0;
  uint64_t jid = 0;
  if (!r.I32(&st) || !r.U64(&jid) || r.remaining() != 0) return false;
  *status = static_cast<autoime::NeuralRerankStatus>(st);
  *job_id = jid;
  return true;
}

bool UdsEngineClient::NeuralRerankPoll(uint64_t session, uint64_t job_id,
                                       uint64_t expected_version,
                                       autoime::NeuralJobResult* out,
                                       std::string* error) {
  if (!out) return false;
  *out = autoime::NeuralJobResult{};
  if (!(capabilities_ & ipc::kCapabilityNeuralRank)) {
    out->status = autoime::NeuralRerankStatus::kUnsupported;
    return true;
  }
  ipc::Writer w;
  w.U64(job_id);
  w.U64(expected_version);
  std::string rep;
  if (!Call(ipc::Op::kNeuralRerankPoll, ipc::Op::kNeuralRerankPoll, session, w.take(), &rep, error))
    return false;
  ipc::Reader r(rep.data(), rep.size());
  int32_t st = 0;
  double job_ms = 0.0, score_ms = 0.0;
  std::string detail;
  uint32_t count = 0;
  uint8_t has_sug = 0;
  if (!r.I32(&st) || !r.Double(&job_ms) || !r.Double(&score_ms) ||
      !r.Str(&detail) || !r.U32(&count) || count > 64) return false;
  out->status = static_cast<autoime::NeuralRerankStatus>(st);
  out->job_ms = job_ms;
  out->score_ms = score_ms;
  out->detail = std::move(detail);
  out->job_id = job_id;
  for (uint32_t i = 0; i < count; ++i) {
    autoime::NeuralViewCandidate vc;
    if (!neural_ipc::ReadViewItem(&r, &vc)) return false;
    vc.id.version = expected_version;
    out->view.push_back(std::move(vc));
  }
  if (!r.U8(&has_sug) || has_sug > 1) return false;
  if (has_sug) {
    if (!neural_ipc::ReadViewItem(&r, &out->suggestion)) return false;
    out->suggestion.id.version = expected_version;
    out->has_suggestion = true;
  }
  return r.remaining() == 0;
}

}  // namespace linux_engine
}  // namespace autoime
