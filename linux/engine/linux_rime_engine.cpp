// AutoInput Linux - native UTF-8 librime adapter implementation (PLAN-021).
#include "linux_rime_engine.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstring>

#include "diag.h"
#include "linux_deployment.h"

namespace autoime {
namespace linux_engine {
namespace {

constexpr char kLocalSegmentOption[] = "_autoime_local_segment";
constexpr char kSegmentSessionOption[] = "_autoime_segment_session";
constexpr char kSegmentRequest[] = "autoime_segment_request";
constexpr char kSegmentResult[] = "autoime_segment_result";
constexpr int kSegmentQueryKey = 0xffca;
constexpr int kSegmentQueryModifiers = 5;

uint64_t NextSnapshotVersion() {
  static std::atomic<uint64_t> counter{0};
  return ++counter;
}

size_t ParseSize(const std::string& value) {
  size_t number = 0;
  const auto result =
      std::from_chars(value.data(), value.data() + value.size(), number);
  return result.ec == std::errc{} && result.ptr == value.data() + value.size()
             ? number
             : 0;
}

bool IsAsciiLetter(unsigned char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool IsAsciiDigit(int ch) { return ch >= '0' && ch <= '9'; }

bool IsTokenSeparator(int ch) { return ch == '-' || ch == '/' || ch == '.'; }

}  // namespace

bool EnglishPunctuationText(int keysym, int modifiers, std::string* utf8) {
  if ((modifiers & ~1) != 0 || keysym <= 0x20 || keysym >= 0x7f ||
      IsAsciiLetter(static_cast<unsigned char>(keysym)) ||
      IsAsciiDigit(keysym))
    return false;
  utf8->assign(1, static_cast<char>(keysym));
  return true;
}

LinuxRimeEngine::~LinuxRimeEngine() { Finalize(); }

void LinuxRimeEngine::Finalize() {
  std::lock_guard<std::mutex> lock(mutex_);
  ShutdownRimeLocked();
}

void LinuxRimeEngine::ShutdownRimeLocked() {
  if (api_ && ready_) {
    for (const auto& kv : snapshot_versions_) {
      if (api_->find_session(kv.first)) {
        api_->destroy_session(kv.first);
      }
    }
    api_->finalize();
  }
  ready_ = false;
  snapshot_versions_.clear();
  neural_contexts_.ClearAll();
  session_settings_gen_.clear();
  pending_commits_.clear();
  last_codes_.clear();
  segment_sessions_.clear();
  segment_commits_.clear();
  literal_compositions_.clear();
}

bool LinuxRimeEngine::EnsureReady(std::string* error) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (ready_) return true;
  if (disabled_) {
    if (error) *error = "engine disabled";
    return false;
  }
  return InitializeLocked(false, error);
}

bool LinuxRimeEngine::Redeploy(std::string* error) {
  std::lock_guard<std::mutex> lock(mutex_);
  ShutdownRimeLocked();
  disabled_ = false;
  fallback_ = false;
  return InitializeLocked(true, error);
}

bool LinuxRimeEngine::InitializeLocked(bool force_full_check,
                                       std::string* error) {
  api_ = rime_get_api();
  if (!api_) {
    disabled_ = true;
    if (error) *error = "rime_get_api returned null";
    return false;
  }
  resources_dir_ = resources_override_.empty()
                       ? linux_deploy::ResolveResourcesDir(exe_dir_)
                       : resources_override_;
  user_dir_ = user_override_.empty() ? linux_deploy::DefaultUserDir()
                                     : user_override_;
  shared_dir_ = shared_override_.empty()
                    ? linux_deploy::ResolveSharedDataDir()
                    : shared_override_;
  runtime_dir_ = runtime_override_.empty()
                     ? linux_deploy::DefaultRuntimeDir()
                     : runtime_override_;
  settings_path_ = settings_path_override_.empty() ? DefaultSettingsPath()
                                                   : settings_path_override_;
  settings_cache_ = UserSettingsCache(settings_path_);

  if (shared_dir_.empty()) {
    disabled_ = true;
    if (error) *error = "rime shared data directory not found";
    return false;
  }

  linux_deploy::EnsureDir(user_dir_);
  const std::string log_dir = user_dir_ + "/logs";
  linux_deploy::EnsureDir(log_dir);

  bool prepared_autoime = false;
  if (!resources_dir_.empty()) {
    const linux_deploy::Status st =
        linux_deploy::Prepare(resources_dir_, user_dir_, runtime_dir_);
    if (st.ok) {
      prepared_autoime = true;
      resources_version_ = st.version;
    }
  }
  WriteDefaultCustomYaml(prepared_autoime ? "autoime_pinyin"
                                          : "luna_pinyin_simp");

  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = shared_dir_.c_str();
  traits.user_data_dir = user_dir_.c_str();
  traits.distribution_name = "AutoInput";
  traits.distribution_code_name = "autoinput";
  traits.distribution_version = "0.3.18";
  traits.app_name = "rime.autoinput";
  traits.log_dir = log_dir.c_str();
  traits.min_log_level = 2;

  if (!setup_done_) {
    api_->setup(&traits);
    setup_done_ = true;
  }
  api_->initialize(&traits);

  const char* engine_ver = api_->get_version ? api_->get_version() : "librime";
  const auto stamp =
      linux_deploy::CheckBuildStamp(user_dir_, shared_dir_, engine_ver);
  const bool need_full =
      force_full_check || stamp != linux_deploy::StampState::kMatch;
  api_->start_maintenance(need_full ? True : False);
  if (api_->join_maintenance_thread) {
    api_->join_maintenance_thread();
  }

  auto try_schema = [&](const char* target_schema) -> bool {
    RimeSessionId s = api_->create_session();
    if (!s) return false;
    api_->select_schema(s, target_schema);
    char current[64]{};
    const bool ok =
        api_->get_current_schema(s, current, sizeof(current)) != False &&
        std::strcmp(current, target_schema) == 0;
    if (ok) {
      api_->process_key(s, 'n', 0);
      api_->process_key(s, 'i', 0);
      RIME_STRUCT(RimeContext, ctx);
      const bool has_cand =
          api_->get_context(s, &ctx) != False && ctx.menu.num_candidates > 0;
      api_->free_context(&ctx);
      api_->destroy_session(s);
      return has_cand;
    }
    api_->destroy_session(s);
    return false;
  };

  if (prepared_autoime && try_schema("autoime_pinyin")) {
    schema_ = "autoime_pinyin";
    linux_deploy::Commit(user_dir_);
    linux_deploy::WriteBuildStamp(user_dir_, shared_dir_, engine_ver);
    ready_ = true;
    diag::Event("rime", "ready_autoime");
    return true;
  }

  // Roll back failed resources and retry previous or luna_pinyin_simp.
  if (prepared_autoime) {
    std::string rb_detail;
    const bool restored = linux_deploy::Rollback(user_dir_, &rb_detail);
    WriteDefaultCustomYaml(restored ? "autoime_pinyin" : "luna_pinyin_simp");
    api_->finalize();
    api_->initialize(&traits);
    api_->start_maintenance(True);
    if (api_->join_maintenance_thread) api_->join_maintenance_thread();
    if (restored && try_schema("autoime_pinyin")) {
      schema_ = "autoime_pinyin";
      fallback_ = true;
      linux_deploy::WriteBuildStamp(user_dir_, shared_dir_, engine_ver);
      ready_ = true;
      diag::Event("rime", "ready_rollback");
      return true;
    }
  }

  if (try_schema("luna_pinyin_simp")) {
    schema_ = "luna_pinyin_simp";
    fallback_ = true;
    ready_ = true;
    diag::Event("rime", "ready_luna");
    return true;
  }

  api_->finalize();
  disabled_ = true;
  if (error) *error = "no working pinyin schema";
  diag::Event("rime", "disabled");
  return false;
}

void LinuxRimeEngine::WriteDefaultCustomYaml(
    const std::string& primary_schema) const {
  const std::string custom = user_dir_ + "/default.custom.yaml";
  std::string wanted =
      "# AutoIME (PLAN-070): pinned schema list with Luna fallback\n"
      "patch:\n"
      "  schema_list:\n"
      "    - schema: " +
      primary_schema + "\n";
  if (primary_schema != "luna_pinyin_simp") {
    wanted += "    - schema: luna_pinyin_simp\n";
  }
  std::string existing;
  if (FILE* f = std::fopen(custom.c_str(), "rb")) {
    char buffer[4096];
    const size_t n = std::fread(buffer, 1, sizeof(buffer), f);
    existing.assign(buffer, n);
    std::fclose(f);
  }
  if (!existing.empty() && existing.find("# AutoIME") != 0) return;
  if (existing == wanted) return;
  if (FILE* f = std::fopen(custom.c_str(), "wb")) {
    std::fwrite(wanted.data(), 1, wanted.size(), f);
    std::fclose(f);
  }
}

void LinuxRimeEngine::ApplySettingsToSession(uintptr_t session,
                                             const UserSettings& s) {
  if (!api_ || !session) return;
  ApplyOutputOptions(s, [&](const char* name, bool value) {
    api_->set_option(session, name, value ? True : False);
  });
  session_settings_gen_[session] = s.generation;
}

uintptr_t LinuxRimeEngine::CreateSession() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_) return 0;
  const RimeSessionId s = api_->create_session();
  if (!s) return 0;
  if (!schema_.empty()) {
    api_->select_schema(s, schema_.c_str());
  }
  const UserSettings& prefs = settings_cache_.Get();
  ApplySettingsToSession(s, prefs);
  snapshot_versions_[s] = NextSnapshotVersion();
  return static_cast<uintptr_t>(s);
}

void LinuxRimeEngine::DestroySession(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!api_ || !session) return;
  EndSegment(session, false);
  segment_commits_.erase(session);
  literal_compositions_.erase(session);
  snapshot_versions_.erase(session);
  session_settings_gen_.erase(session);
  pending_commits_.erase(session);
  last_codes_.erase(session);
  neural_contexts_.Clear(session);
  if (api_->find_session(session)) {
    api_->destroy_session(session);
  }
}

bool LinuxRimeEngine::HasSession(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  return ready_ && api_ && session && api_->find_session(session) != False;
}

void LinuxRimeEngine::SyncSettingsIfIdle(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || !session) return;
  const char* input = api_->get_input(session);
  if (input && *input) return;
  const UserSettings& prefs = settings_cache_.Get();
  const auto it = session_settings_gen_.find(session);
  if (it == session_settings_gen_.end() || it->second != prefs.generation) {
    ApplySettingsToSession(session, prefs);
  }
}

bool LinuxRimeEngine::ProcessKey(uintptr_t session, int keysym, int modifiers) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || !session) return false;
  const char* before_input = api_->get_input(session);
  if (!before_input || !*before_input) {
    const UserSettings& prefs = settings_cache_.Get();
    const auto it = session_settings_gen_.find(session);
    if (it == session_settings_gen_.end() || it->second != prefs.generation) {
      ApplySettingsToSession(session, prefs);
    }
  }

  // Tab or '|' toggles local segmentation while composing.
  if (before_input && *before_input &&
      ((keysym == 0xff09 && modifiers == 0) ||
       (keysym == '|' && modifiers == 1)) &&
      ToggleSegmentLocked(session, 0)) {
    return true;
  }

  const auto seg = segment_sessions_.find(session);
  if (seg != segment_sessions_.end()) {
    SegmentSession& state = seg->second;
    if (keysym == 0xff1b) {  // Escape cancels segmented composition.
      EndSegment(session, true);
      return true;
    }
    if (keysym == 0xff0d) {  // Enter commits raw text for remaining part.
      std::string text;
      for (const SegmentPart& part : state.parts) text += part.display;
      const char* raw = api_->get_input(session);
      if (raw && std::strlen(raw) >= state.locked_end()) {
        text += raw + state.locked_end();
      }
      EndSegment(session, true);
      if (!text.empty()) {
        SegmentPart raw_word;
        raw_word.display = text;
        segment_commits_[session] =
            SegmentCommit{std::move(raw_word), 0, false};
      }
      snapshot_versions_.erase(session);
      return true;
    }
    if (keysym == ' ' && modifiers == 0) {
      RIME_STRUCT(RimeContext, ctx);
      if (!api_->get_context(session, &ctx)) return false;
      const int index = ctx.menu.highlighted_candidate_index;
      api_->free_context(&ctx);
      return index >= 0 &&
             SelectSegmentCandidate(session, static_cast<size_t>(index));
    }
    if (keysym >= '1' && keysym <= '9' && modifiers == 0) {
      return SelectSegmentCandidate(session, static_cast<size_t>(keysym - '1'));
    }
    const size_t caret = api_->get_caret_pos ? api_->get_caret_pos(session) : 0;
    const size_t locked = state.locked_end();
    if (locked && keysym == 0xff08 && caret == locked) {
      state.parts.pop_back();
      state.local_end = 0;
      api_->set_option(session, kLocalSegmentOption, False);
      api_->set_caret_pos(session, state.locked_end());
      const char* raw = api_->get_input(session);
      if (raw) api_->set_caret_pos(session, std::strlen(raw));
      if (state.parts.empty()) EndSegment(session, false);
      snapshot_versions_.erase(session);
      return true;
    }
    if (locked && (keysym == 0xff50 || (keysym == 0xff51 && caret == locked))) {
      if (state.local_end) ToggleSegmentLocked(session, 0);
      api_->set_caret_pos(session, locked);
      snapshot_versions_.erase(session);
      return true;
    }
    const bool edit_raw =
        (keysym >= 'A' && keysym <= 'z' &&
         IsAsciiLetter(static_cast<unsigned char>(keysym))) ||
        keysym == '\'' || keysym == 0xff08 || keysym == 0xffff ||
        keysym == 0xff09 || (keysym >= 0xff50 && keysym <= 0xff53) ||
        keysym == 0xff57;
    if (edit_raw && state.local_end) {
      ToggleSegmentLocked(session, 0);
      api_->set_caret_pos(session, caret);
    }
    if ((keysym == 0xff08 || keysym == 0xffff) && (modifiers & ~1) == 0) {
      if (keysym == 0xff08 && caret <= locked) return true;
      const char* input = api_->get_input(session);
      std::string raw = input ? input : "";
      const size_t at = keysym == 0xff08 ? caret - 1 : caret;
      if (at >= raw.size()) return true;
      raw.erase(at, 1);
      if (!api_->set_input || !api_->set_input(session, raw.c_str()))
        return false;
      api_->set_caret_pos(session, at);
      if (raw.empty()) EndSegment(session, false);
      snapshot_versions_.erase(session);
      return true;
    }
    const bool symbol = keysym > ' ' && keysym <= '~' &&
                        !IsAsciiLetter(static_cast<unsigned char>(keysym)) &&
                        keysym != '\'' && (modifiers & ~1) == 0;
    if (symbol && segment_sessions_.count(session)) {
      RIME_STRUCT(RimeContext, ctx);
      if (!api_->get_context(session, &ctx)) return false;
      const bool page_forward = keysym == '.' || keysym == '=';
      const bool page_backward =
          keysym == '-' || (keysym == ',' && ctx.menu.page_no > 0);
      const bool page =
          ctx.menu.num_candidates > 0 && (page_forward || page_backward);
      std::string text = ctx.commit_text_preview ? ctx.commit_text_preview : "";
      api_->free_context(&ctx);
      if (page) {
        api_->process_key(session, page_forward ? 0xff56 : 0xff55, 0);
        snapshot_versions_.erase(session);
        return true;
      }
      EndSegment(session, true);
      const bool eaten = api_->process_key(session, keysym, modifiers) != False;
      RIME_STRUCT(RimeCommit, cmt);
      if (api_->get_commit(session, &cmt)) {
        if (cmt.text) text += cmt.text;
        api_->free_commit(&cmt);
      }
      if (!text.empty()) {
        SegmentPart sym_word;
        sym_word.display = text;
        segment_commits_[session] =
            SegmentCommit{std::move(sym_word), 0, false};
      }
      snapshot_versions_.erase(session);
      return eaten;
    }
    snapshot_versions_.erase(session);
    const bool eaten = api_->process_key(session, keysym, modifiers) != False;
    const char* remaining = api_->get_input(session);
    if (!remaining || !*remaining) EndSegment(session, false);
    return eaten;
  }

  if ((modifiers & ~1) == 0) {
    auto literal = literal_compositions_.find(session);
    if (literal != literal_compositions_.end() && !literal->second.committed) {
      snapshot_versions_.erase(session);
      return ProcessLiteralKey(session, literal->second, keysym);
    }
    if (IsTokenSeparator(keysym) && StartLiteralComposition(session, keysym)) {
      snapshot_versions_.erase(session);
      return true;
    }
  }

  snapshot_versions_.erase(session);
  const Bool consumed = api_->process_key(session, keysym, modifiers);
  const char* after_input = api_->get_input(session);
  if (after_input && *after_input) {
    last_codes_[session] = after_input;
  }
  return consumed != False;
}

bool LinuxRimeEngine::GetContext(uintptr_t session, Utf8Snapshot* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!out || !ready_ || !api_ || !session) return false;
  *out = Utf8Snapshot{};

  const auto lit_it = literal_compositions_.find(session);
  if (lit_it != literal_compositions_.end() && !lit_it->second.committed) {
    const LiteralComposition& lit = lit_it->second;
    out->is_composing = !lit.text.empty();
    out->preedit = lit.text;
    out->preedit_cursor = static_cast<int>(lit.caret);
    out->preedit_sel_start = 0;
    out->preedit_sel_end = static_cast<int>(lit.text.size());
    out->commit_preview = lit.text;
    if (!lit.text.empty()) {
      out->candidates.push_back(lit.text);
      out->comments.emplace_back("");
      out->labels.emplace_back("1");
    }
    out->highlighted = 0;
    out->page_no = 0;
    out->is_last_page = true;
    uint64_t ver = snapshot_versions_[session];
    if (!ver) {
      ver = NextSnapshotVersion();
      snapshot_versions_[session] = ver;
    }
    out->version = ver;
    return true;
  }

  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return false;

  if (ctx.composition.preedit) {
    out->preedit = ctx.composition.preedit;
  }
  out->preedit_cursor = ctx.composition.cursor_pos;
  out->preedit_sel_start = ctx.composition.sel_start;
  out->preedit_sel_end = ctx.composition.sel_end;
  out->is_composing = ctx.composition.length > 0;
  if (ctx.commit_text_preview) {
    out->commit_preview = ctx.commit_text_preview;
  }
  out->highlighted = ctx.menu.highlighted_candidate_index;
  out->page_no = ctx.menu.page_no;
  out->is_last_page = ctx.menu.is_last_page != False;
  if (ctx.menu.select_keys) {
    out->select_keys = ctx.menu.select_keys;
  }
  for (int i = 0; i < ctx.menu.num_candidates; ++i) {
    const auto& cand = ctx.menu.candidates[i];
    out->candidates.emplace_back(cand.text ? cand.text : "");
    out->comments.emplace_back(cand.comment ? cand.comment : "");
    if (ctx.select_labels && ctx.select_labels[i]) {
      out->labels.emplace_back(ctx.select_labels[i]);
    } else if (i < 9) {
      out->labels.emplace_back(std::to_string(i + 1));
    } else {
      out->labels.emplace_back("0");
    }
  }
  api_->free_context(&ctx);

  uint64_t ver = snapshot_versions_[session];
  if (!ver) {
    ver = NextSnapshotVersion();
    snapshot_versions_[session] = ver;
  }
  out->version = ver;

  const auto segment = segment_sessions_.find(session);
  if (segment != segment_sessions_.end()) {
    const SegmentSession& state = segment->second;
    std::string prefix;
    for (const SegmentPart& part : state.parts) prefix += part.display;
    out->segment_prefix_end = static_cast<int>(prefix.size());
    out->segment_local = state.local_end != 0;
    if (out->segment_local || !prefix.empty()) {
      const char* input = api_->get_input ? api_->get_input(session) : nullptr;
      const std::string raw = input ? input : "";
      const size_t start = (std::min)(state.locked_end(), raw.size());
      const std::string gap = prefix.empty() ? "" : " ";
      const std::string tail =
          !out->segment_local &&
                  out->preedit.compare(0, prefix.size(), prefix) == 0
              ? out->preedit.substr(prefix.size())
              : raw.substr(start);
      if (!tail.empty()) {
        out->preedit = prefix + gap + tail;
        if (out->segment_local) {
          out->preedit_sel_start =
              out->segment_prefix_end + static_cast<int>(gap.size());
          out->preedit_sel_end =
              out->preedit_sel_start + static_cast<int>(state.local_end - start);
          out->preedit_cursor = out->preedit_sel_end;
        } else {
          out->preedit_cursor += static_cast<int>(gap.size());
          out->preedit_sel_start += static_cast<int>(gap.size());
          out->preedit_sel_end += static_cast<int>(gap.size());
        }
      }
    }
  }
  out->segment_available =
      out->segment_local ||
      (!out->candidates.empty() && SegmentBoundary(session) != 0);
  if (schema_ == "autoime_pinyin" && segment == segment_sessions_.end() &&
      out->highlighted >= 0 &&
      static_cast<size_t>(out->highlighted) < out->candidates.size()) {
    const SegmentPart item =
        SegmentCandidate(session, static_cast<size_t>(out->highlighted));
    if (!item.reading.empty()) {
      const std::string cnt =
          SegmentQuery(session, "lookup\t" + item.reading + "\t" + item.text);
      int commits = -1;
      const auto parsed =
          std::from_chars(cnt.data(), cnt.data() + cnt.size(), commits);
      out->can_forget_highlighted =
          parsed.ec == std::errc{} && parsed.ptr == cnt.data() + cnt.size() &&
          commits >= 0;
    }
  }
  return true;
}

EngineStatus LinuxRimeEngine::GetStatus(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  EngineStatus st;
  st.disabled = disabled_ || !ready_;
  if (!ready_ || !api_ || !session) return st;
  RIME_STRUCT(RimeStatus, rs);
  if (api_->get_status(session, &rs)) {
    st.ascii_mode = rs.is_ascii_mode != False;
    st.disabled = rs.is_disabled != False || st.disabled;
    api_->free_status(&rs);
  }
  return st;
}

bool LinuxRimeEngine::SetOption(uintptr_t session, const char* name,
                                bool value) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || !session || !name) return false;
  api_->set_option(session, name, value ? True : False);
  return true;
}

bool LinuxRimeEngine::SelectCandidateOnPage(uintptr_t session,
                                            size_t page_index,
                                            uint64_t version,
                                            bool require_complete) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || !session) return false;
  if (version && snapshot_versions_[session] != version) return false;
  if (require_complete && !CandidateCoversInput(session, page_index))
    return false;
  if (segment_sessions_.count(session))
    return SelectSegmentCandidate(session, page_index);
  const auto lit_it = literal_compositions_.find(session);
  if (lit_it != literal_compositions_.end() && !lit_it->second.committed) {
    if (page_index != 0) return false;
    lit_it->second.committed = true;
    snapshot_versions_.erase(session);
    return true;
  }
  snapshot_versions_.erase(session);
  if (api_->select_candidate_on_current_page)
    return api_->select_candidate_on_current_page(session, page_index) != False;
  return false;
}

bool LinuxRimeEngine::ConsumeCommit(uintptr_t session, std::string* utf8,
                                    uint64_t* token) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!utf8 || !ready_ || !api_ || !session) return false;
  utf8->clear();
  if (token) *token = 0;

  const auto lit_it = literal_compositions_.find(session);
  if (lit_it != literal_compositions_.end() && lit_it->second.committed) {
    *utf8 = lit_it->second.text;
    literal_compositions_.erase(lit_it);
    return !utf8->empty();
  }

  const auto seg_commit = segment_commits_.find(session);
  if (seg_commit != segment_commits_.end() && !seg_commit->second.consumed) {
    seg_commit->second.consumed = true;
    *utf8 = seg_commit->second.word.display;
    const uint64_t tok = seg_commit->second.token;
    if (token) *token = tok;
    if (tok) {
      pending_commits_[session] =
          PendingCommit{tok, seg_commit->second.word.reading,
                        seg_commit->second.word.text};
    }
    return true;
  }

  RIME_STRUCT(RimeCommit, commit);
  if (!api_->get_commit(session, &commit)) return false;
  const bool has = commit.text != nullptr && *commit.text != '\0';
  if (has) {
    *utf8 = commit.text;
    const uint64_t tok = NextSnapshotVersion();
    if (token) *token = tok;
    pending_commits_[session] =
        PendingCommit{tok, last_codes_[session], *utf8};
  }
  api_->free_commit(&commit);
  return has;
}

bool LinuxRimeEngine::ConfirmCommit(uintptr_t session, uint64_t token,
                                    bool accepted) {
  std::lock_guard<std::mutex> lock(mutex_);
  const auto it = pending_commits_.find(session);
  if (it == pending_commits_.end()) return true;
  if (token && it->second.token != token) return false;
  const PendingCommit pc = it->second;
  pending_commits_.erase(it);

  const auto seg_it = segment_commits_.find(session);
  if (seg_it != segment_commits_.end() && seg_it->second.token == token) {
    if (accepted && !pc.code.empty() && !pc.text.empty()) {
      SegmentQuery(session, "learn\t" + pc.code + "\t" + pc.text);
    }
    segment_commits_.erase(seg_it);
    return true;
  }

  if (!accepted && !pc.text.empty()) {
    SegmentQuery(session, "forget\t" + pc.code + "\t" + pc.text);
  }
  return true;
}

bool LinuxRimeEngine::ForgetCommit(uintptr_t session,
                                   const std::string& text_utf8) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || !session || text_utf8.empty()) return false;
  const std::string code = last_codes_[session];
  return SegmentQuery(session, "forget\t" + code + "\t" + text_utf8) == "ok";
}

void LinuxRimeEngine::Clear(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || !session) return;
  EndSegment(session, true);
  segment_commits_.erase(session);
  literal_compositions_.erase(session);
  snapshot_versions_.erase(session);
  pending_commits_.erase(session);
  last_codes_.erase(session);
  api_->clear_composition(session);
}

std::string LinuxRimeEngine::SegmentQuery(uintptr_t session,
                                          const std::string& request) {
  if (!api_ || !session || !api_->set_property || !api_->get_property)
    return {};
  api_->set_property(session, kSegmentRequest, request.c_str());
  api_->set_property(session, kSegmentResult, "");
  api_->process_key(session, kSegmentQueryKey, kSegmentQueryModifiers);
  char buf[16384]{};
  if (api_->get_property(session, kSegmentResult, buf, sizeof(buf))) {
    return std::string(buf);
  }
  return {};
}

size_t LinuxRimeEngine::SegmentBoundary(uintptr_t session) {
  return ParseSize(SegmentQuery(session, "boundary"));
}

bool LinuxRimeEngine::QuerySegmentState(uintptr_t session, bool* available,
                                        bool* local, int* prefix_end,
                                        bool* can_forget) {
  *available = false;
  *local = false;
  *prefix_end = 0;
  *can_forget = false;
  if (!api_ || !session || schema_ != "autoime_pinyin") return false;
  const auto seg = segment_sessions_.find(session);
  if (seg != segment_sessions_.end()) {
    *local = seg->second.local_end != 0;
    *available = *local || SegmentBoundary(session) > seg->second.locked_end();
    size_t len = 0;
    for (const auto& p : seg->second.parts) len += p.display.size();
    *prefix_end = static_cast<int>(len);
    return true;
  }
  *available = SegmentBoundary(session) > 0;
  return true;
}

LinuxRimeEngine::SegmentPart LinuxRimeEngine::SegmentCandidate(
    uintptr_t session, size_t page_index) {
  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return {};
  const size_t count = static_cast<size_t>(ctx.menu.num_candidates);
  if (!ctx.menu.candidates || page_index >= count) {
    api_->free_context(&ctx);
    return {};
  }
  const size_t absolute =
      static_cast<size_t>(ctx.menu.page_size) * ctx.menu.page_no + page_index;
  SegmentPart part;
  if (const char* display = ctx.menu.candidates[page_index].text)
    part.display = display;
  api_->free_context(&ctx);
  const std::string identity = SegmentQuery(session, std::to_string(absolute));
  const size_t first = identity.find('\t');
  if (first == std::string::npos) return {};
  const size_t second = identity.find('\t', first + 1);
  if (second == std::string::npos) return {};
  part.end = ParseSize(identity.substr(0, first));
  part.reading = identity.substr(first + 1, second - first - 1);
  part.text = identity.substr(second + 1);
  return part;
}

bool LinuxRimeEngine::ToggleSegment(uintptr_t session, uint64_t version) {
  std::lock_guard<std::mutex> lock(mutex_);
  return ToggleSegmentLocked(session, version);
}

bool LinuxRimeEngine::ToggleSegmentLocked(uintptr_t session, uint64_t version) {
  if (!api_ || !session || schema_ != "autoime_pinyin") return false;
  if (version && snapshot_versions_[session] != version) return false;
  const auto found = segment_sessions_.find(session);
  if (found != segment_sessions_.end() && found->second.local_end) {
    snapshot_versions_.erase(session);
    found->second.local_end = 0;
    if (found->second.parts.empty()) {
      EndSegment(session, false);
    } else {
      api_->set_option(session, kLocalSegmentOption, False);
    }
    const char* raw = api_->get_input(session);
    if (raw) api_->set_caret_pos(session, std::strlen(raw));
    return true;
  }
  const size_t end = SegmentBoundary(session);
  if (!end ||
      (found != segment_sessions_.end() && end <= found->second.locked_end()))
    return false;
  snapshot_versions_.erase(session);
  auto [it, inserted] = segment_sessions_.try_emplace(session);
  if (inserted) {
    it->second.auto_commit = api_->get_option(session, "_auto_commit") != False;
    api_->set_option(session, "_auto_commit", False);
    api_->set_option(session, kSegmentSessionOption, True);
  }
  it->second.local_end = end;
  api_->set_option(session, kLocalSegmentOption, True);
  api_->set_caret_pos(session, end);
  return true;
}

void LinuxRimeEngine::EndSegment(uintptr_t session, bool clear) {
  const auto found = segment_sessions_.find(session);
  if (found == segment_sessions_.end()) return;
  if (clear) api_->clear_composition(session);
  api_->set_option(session, kLocalSegmentOption, False);
  api_->set_option(session, kSegmentSessionOption, False);
  api_->set_option(session, "_auto_commit",
                   found->second.auto_commit ? True : False);
  segment_sessions_.erase(found);
}

bool LinuxRimeEngine::SelectSegmentCandidate(uintptr_t session,
                                             size_t page_index) {
  auto& segmented = segment_sessions_.at(session);
  SegmentPart part = SegmentCandidate(session, page_index);
  const char* raw = api_->get_input(session);
  const size_t size = raw ? std::strlen(raw) : 0;
  if (part.display.empty() || part.text.empty() || part.reading.empty() ||
      part.end <= segmented.locked_end() || part.end > size ||
      (segmented.local_end && part.end != segmented.local_end) ||
      !api_->select_candidate_on_current_page ||
      !api_->select_candidate_on_current_page(session, page_index)) {
    return false;
  }
  segmented.parts.push_back(std::move(part));
  snapshot_versions_.erase(session);
  if (segmented.locked_end() < size) {
    segmented.local_end = 0;
    api_->set_option(session, kLocalSegmentOption, False);
    return true;
  }
  SegmentPart word;
  for (const auto& piece : segmented.parts) {
    word.display += piece.display;
    word.text += piece.text;
    if (!word.reading.empty()) word.reading += ' ';
    word.reading += piece.reading;
  }
  segment_commits_[session] =
      SegmentCommit{std::move(word), NextSnapshotVersion(), false};
  EndSegment(session, true);
  return true;
}

bool LinuxRimeEngine::CandidateCoversInput(uintptr_t session,
                                           size_t page_index) {
  if (!api_ || !session || !api_->get_input) return false;
  const auto seg = segment_sessions_.find(session);
  if (seg != segment_sessions_.end() && seg->second.local_end) return false;
  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return false;
  const bool valid = page_index < static_cast<size_t>(ctx.menu.num_candidates);
  const size_t absolute =
      static_cast<size_t>(ctx.menu.page_size) * ctx.menu.page_no + page_index;
  api_->free_context(&ctx);
  if (!valid) return false;
  const char* input = api_->get_input(session);
  const size_t length = input ? std::strlen(input) : 0;
  return length != 0 &&
         ParseSize(SegmentQuery(session,
                                "candidate_end:" + std::to_string(absolute))) ==
             length;
}

bool LinuxRimeEngine::ForgetLearnedCandidate(uintptr_t session,
                                             size_t page_index,
                                             uint64_t version) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!api_ || !session || !version || snapshot_versions_[session] != version ||
      segment_sessions_.count(session))
    return false;
  const SegmentPart item = SegmentCandidate(session, page_index);
  if (item.reading.empty() ||
      SegmentQuery(session, "forget\t" + item.reading + "\t" + item.text) !=
          "ok")
    return false;
  snapshot_versions_.erase(session);
  api_->set_option(session, kLocalSegmentOption, False);
  return true;
}

bool LinuxRimeEngine::LookupOffline(LookupKind kind, const std::string& code,
                                    uint32_t page,
                                    std::vector<std::string>* items,
                                    bool* more) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!ready_ || !api_ || shared_dir_.empty()) return false;
  return offline_lookup_.LookupUtf8(shared_dir_, api_, kind, code, page, items,
                                    more);
}

int LinuxRimeEngine::LearnedCommitCount(uintptr_t session,
                                          const std::string& reading,
                                          const std::string& text) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!api_ || !session || schema_ != "autoime_pinyin") return -1;
  const std::string count =
      SegmentQuery(session, "lookup\t" + reading + "\t" + text);
  int commits = -1;
  const auto parsed =
      std::from_chars(count.data(), count.data() + count.size(), commits);
  return parsed.ec == std::errc{} && parsed.ptr == count.data() + count.size()
             ? commits
             : -1;
}

bool LinuxRimeEngine::StartLiteralComposition(uintptr_t session, int keysym) {
  if (schema_ != "autoime_pinyin" || !api_->get_input ||
      !api_->get_caret_pos || !api_->set_input || !api_->set_caret_pos ||
      !api_->get_option || api_->get_option(session, "ascii_mode")) {
    return false;
  }
  const char* input = api_->get_input(session);
  if (!input) return false;
  std::string raw(input);
  if (raw.size() < 2 || api_->get_caret_pos(session) != raw.size() ||
      !std::all_of(raw.begin(), raw.end(),
                   [](unsigned char c) { return IsAsciiLetter(c); })) {
    return false;
  }

  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return false;
  if (keysym == '.' && ctx.menu.page_no > 0) {
    api_->free_context(&ctx);
    return false;
  }
  bool unconverted = false;
  if (ctx.composition.preedit && ctx.composition.sel_start == 0 &&
      ctx.commit_text_preview) {
    std::string preedit(ctx.composition.preedit);
    const int end = ctx.composition.sel_end;
    size_t covered = 0;
    if (end > 0 && static_cast<size_t>(end) <= preedit.size()) {
      covered = static_cast<size_t>(end) -
                static_cast<size_t>(
                    std::count(preedit.begin(), preedit.begin() + end, ' '));
    }
    preedit.erase(std::remove(preedit.begin(), preedit.end(), ' '),
                  preedit.end());
    const std::string preview(ctx.commit_text_preview);
    if (preedit == raw && ctx.menu.num_candidates == 0) {
      unconverted = (preview == raw);
    } else if (preedit == raw && covered > 0 && covered < raw.size() &&
               ctx.menu.candidates) {
      const std::string tail = raw.substr(covered);
      const size_t prefix_size =
          preview.size() > tail.size() ? preview.size() - tail.size() : 0;
      const bool raw_tail =
          prefix_size && preview.compare(prefix_size, tail.size(), tail) == 0;
      for (int i = 0; raw_tail && i < ctx.menu.num_candidates; ++i) {
        const char* candidate = ctx.menu.candidates[i].text;
        if (!candidate) continue;
        if (preview == candidate) {
          unconverted = false;
          break;
        }
        if (std::strlen(candidate) == prefix_size &&
            preview.compare(0, prefix_size, candidate) == 0) {
          unconverted = true;
        }
      }
    }
  }
  api_->free_context(&ctx);
  if (!unconverted) return false;
  api_->clear_composition(session);
  raw.push_back(static_cast<char>(keysym));
  const size_t caret = raw.size();
  literal_compositions_[session] = {std::move(raw), caret, false};
  return true;
}

bool LinuxRimeEngine::ProcessLiteralKey(uintptr_t session,
                                        LiteralComposition& literal,
                                        int keysym) {
  switch (keysym) {
    case 0xff1b:  // Escape
      literal_compositions_.erase(session);
      return true;
    case 0xff0d:  // Return
    case ' ':     // Space
      literal.committed = true;
      return true;
    case 0xff50:  // Home
      literal.caret = 0;
      return true;
    case 0xff57:  // End
      literal.caret = literal.text.size();
      return true;
    case 0xff51:  // Left
      if (literal.caret > 0) --literal.caret;
      return true;
    case 0xff53:  // Right
      if (literal.caret < literal.text.size()) ++literal.caret;
      return true;
    case 0xff08:  // Backspace
      if (literal.caret > 0) literal.text.erase(--literal.caret, 1);
      break;
    case 0xffff:  // Delete
      if (literal.caret < literal.text.size())
        literal.text.erase(literal.caret, 1);
      break;
    default:
      if (keysym <= ' ' || keysym >= 0x7f) return false;
      literal.text.insert(literal.caret++, 1, static_cast<char>(keysym));
      return true;
  }
  if (literal.text.empty()) {
    literal_compositions_.erase(session);
  } else if (std::all_of(literal.text.begin(), literal.text.end(),
                         [](unsigned char c) { return IsAsciiLetter(c); }) &&
             api_->set_input(session, literal.text.c_str())) {
    api_->set_caret_pos(session, literal.caret);
    literal_compositions_.erase(session);
  }
  return true;
}

}  // namespace linux_engine
}  // namespace autoime

namespace autoime {
namespace linux_engine {
bool LinuxRimeEngine::NeuralSessionLocalClean(uintptr_t session) const {
  if (!session || segment_sessions_.count(session)) return false;
  const auto lit = literal_compositions_.find(session);
  if (lit != literal_compositions_.end() && !lit->second.committed) return false;
  return true;
}

bool LinuxRimeEngine::EnumerateNeuralPoolLocked(uintptr_t session,
                                                 NeuralPool* out) {
  if (!out) return false;
  *out = NeuralPool{};
  if (!ready_ || !api_ || !session || schema_ != "autoime_pinyin" ||
      !api_->get_property || !api_->set_property) {
    out->status = NeuralPoolStatus::kUnsupported;
    return true;
  }
  uint64_t ver = snapshot_versions_[session];
  if (!ver) {
    ver = NextSnapshotVersion();
    snapshot_versions_[session] = ver;
  }
  struct RawView {
    bool ok = false, is_composing = false;
    int page_no = 0, hl = 0, page_size = 5;
    std::string preedit;
    std::vector<std::string> cands;
  };
  auto capture = [&]() {
    RawView v;
    RIME_STRUCT(RimeContext, ctx);
    if (!api_->get_context(session, &ctx)) return v;
    v.ok = true;
    v.is_composing = ctx.composition.length > 0;
    if (ctx.composition.preedit) v.preedit = ctx.composition.preedit;
    v.page_no = ctx.menu.page_no;
    v.hl = ctx.menu.highlighted_candidate_index;
    v.page_size = ctx.menu.page_size > 0 ? ctx.menu.page_size : 5;
    for (int i = 0; i < ctx.menu.num_candidates; ++i)
      v.cands.emplace_back(ctx.menu.candidates[i].text ? ctx.menu.candidates[i].text : "");
    api_->free_context(&ctx);
    return v;
  };
  const RawView before = capture();
  out->version = ver;
  out->page_no = before.page_no;
  out->highlighted = before.hl;
  out->page_size = before.page_size;
  const char* raw_in = api_->get_input ? api_->get_input(session) : nullptr;
  const std::string input = raw_in ? raw_in : "";
  out->input_len = static_cast<int32_t>(input.size());
  const bool ascii = api_->get_option && api_->get_option(session, "ascii_mode") != False;
  const bool local_clean = NeuralSessionLocalClean(session);

  if (input.empty() || !before.is_composing || !before.ok) {
    out->status = NeuralPoolStatus::kEmptyInput;
    return true;
  }
  if (ascii || !local_clean) {
    out->status = NeuralPoolStatus::kProtectedLocal;
    out->termination = "protected_local";
    return true;
  }

  out->status = NeuralPoolStatus::kOk;
  out->termination.clear();
  for (uint32_t start = 0; start < kNeuralMaxScan; start += kNeuralLuaBatch) {
    if (out->pool.size() >= kNeuralPoolWidth) break;
    const std::string req = "pool:" + std::to_string(start) + ":" +
                            std::to_string(kNeuralLuaBatch);
    const std::string reply = SegmentQuery(session, req);
    if (reply.rfind("POOL\n", 0) != 0) {
      out->status = NeuralPoolStatus::kError;
      out->termination = "query_error";
      return true;
    }
    std::vector<PoolCandidate> slice;
    if (!ParseLuaPoolSlice(reply.substr(5), &slice)) {
      out->status = NeuralPoolStatus::kError;
      out->termination = "parse_error";
      return true;
    }
    if (slice.empty()) {
      out->termination = "exhausted";
      break;
    }
    for (const auto& item : slice) {
      if (item.abs_index != static_cast<int32_t>(out->observed.size())) {
        out->status = NeuralPoolStatus::kError;
        out->termination = "index_mismatch";
        return true;
      }
      if (item.abs_index == 0) {
        out->has_leader = true;
        out->leader = item;
      }
      const bool covers = item.end_pos == static_cast<int32_t>(input.size());
      ObservedCandidate obs;
      obs.abs_index = item.abs_index;
      obs.covers_input = covers;
      obs.text = item.text;
      obs.reading = item.reading;
      obs.genuine_text = item.genuine_text;
      out->observed.push_back(std::move(obs));
      if (covers && out->pool.size() < kNeuralPoolWidth) out->pool.push_back(item);
    }
    out->raw_scanned = static_cast<uint32_t>(out->observed.size());
    if (out->pool.size() >= kNeuralPoolWidth) {
      out->termination = "pool_full";
      break;
    }
    if (slice.size() < kNeuralLuaBatch) {
      out->termination = "exhausted";
      break;
    }
  }
  if (out->termination.empty())
    out->termination = out->pool.size() >= kNeuralPoolWidth ? "pool_full" : "scan_limit";
  RefreshNeuralPoolClassification(out, input, local_clean);

  const RawView after = capture();
  const auto vit = snapshot_versions_.find(session);
  const bool invariant = after.ok && vit != snapshot_versions_.end() &&
      vit->second == ver && after.page_no == before.page_no &&
      after.hl == before.hl && after.cands == before.cands &&
      after.preedit == before.preedit;
  if (!invariant) {
    out->status = NeuralPoolStatus::kError;
    out->termination = "invariant_breach";
  }
  return true;
}

bool LinuxRimeEngine::EnumerateNeuralPool(uintptr_t session, NeuralPool* out) {
  std::lock_guard<std::mutex> lock(mutex_);
  return EnumerateNeuralPoolLocked(session, out);
}

bool LinuxRimeEngine::NeuralSetContext(uintptr_t session, bool clear,
                                       const std::string& text_utf8) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!session || (!clear && text_utf8.size() > 4096)) return false;
  if (clear) neural_contexts_.Clear(session);
  else neural_contexts_.Append(session, text_utf8);
  return true;
}

std::string LinuxRimeEngine::NeuralContextText(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  return neural_contexts_.Get(session);
}

uint64_t LinuxRimeEngine::NeuralContextEpoch(uintptr_t session) {
  std::lock_guard<std::mutex> lock(mutex_);
  return neural_contexts_.Epoch(session);
}

bool LinuxRimeEngine::SelectNeuralCandidateLocked(
    uintptr_t session, uint8_t action, const NativeCandidateIdentity& id,
    NeuralSelectStatus* status) {
  if (!status) return false;
  *status = NeuralSelectStatus::kUnavailable;
  if (!ready_ || !api_ || !session || !id.version) return true;
  if (action != 1 && action != 2) {
    *status = NeuralSelectStatus::kIdentityMismatch;
    return true;
  }
  const auto vit = snapshot_versions_.find(session);
  if (vit == snapshot_versions_.end() || vit->second != id.version) {
    *status = NeuralSelectStatus::kStale;
    return true;
  }
  if (!NeuralSessionLocalClean(session) || id.abs_index < 0 ||
      (api_->get_option && api_->get_option(session, "ascii_mode") != False)) {
    *status = NeuralSelectStatus::kProtectedLocal;
    return true;
  }
  const char* raw_in = api_->get_input ? api_->get_input(session) : nullptr;
  const int32_t input_len = static_cast<int32_t>(raw_in ? std::strlen(raw_in) : 0);
  if (input_len == 0 || id.end_pos != input_len) {
    *status = NeuralSelectStatus::kIncomplete;
    return true;
  }
  const std::string reply = SegmentQuery(session, "pool:" +
                                         std::to_string(id.abs_index) + ":1");
  std::vector<PoolCandidate> slice;
  if (reply.rfind("POOL\n", 0) != 0 || !ParseLuaPoolSlice(reply.substr(5), &slice) ||
      slice.size() != 1) {
    *status = NeuralSelectStatus::kIdentityMismatch;
    return true;
  }
  const PoolCandidate& c = slice[0];
  if (c.abs_index != id.abs_index || c.end_pos != input_len || c.end_pos != id.end_pos) {
    *status = NeuralSelectStatus::kIncomplete;
    return true;
  }
  if (c.text != id.text || c.reading != id.reading || c.genuine_text != id.genuine_text ||
      c.text.empty()) {
    *status = NeuralSelectStatus::kIdentityMismatch;
    return true;
  }
  const auto vit2 = snapshot_versions_.find(session);
  if (vit2 == snapshot_versions_.end() || vit2->second != id.version) {
    *status = NeuralSelectStatus::kStale;
    return true;
  }
  if (action == 2) {
    if (c.reading.empty() || c.genuine_text.empty() ||
        SegmentQuery(session, "forget\t" + c.reading + "\t" + c.genuine_text) != "ok") {
      *status = NeuralSelectStatus::kUnavailable;
      return true;
    }
    snapshot_versions_.erase(session);
    if (api_->set_option) api_->set_option(session, kLocalSegmentOption, False);
    *status = NeuralSelectStatus::kForgot;
    return true;
  }
  snapshot_versions_.erase(session);
  *status = (api_->select_candidate &&
             api_->select_candidate(session, static_cast<size_t>(id.abs_index)) != False)
                ? NeuralSelectStatus::kSelected : NeuralSelectStatus::kUnavailable;
  return true;
}

bool LinuxRimeEngine::SelectNeuralCandidate(
    uintptr_t session, uint8_t action, const NativeCandidateIdentity& id,
    NeuralSelectStatus* status) {
  std::lock_guard<std::mutex> lock(mutex_);
  return SelectNeuralCandidateLocked(session, action, id, status);
}

bool LinuxRimeEngine::VerifyNeuralPredictionPinyin(
    uintptr_t session, const std::string& code, const std::string& text_utf8,
    bool* match) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!match) return false;
  *match = false;
  if (!ready_ || !api_ || !session || code.empty() || text_utf8.empty()) return true;
  for (unsigned char ch : code) {
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '\'' || ch == ' ')) {
      return true;
    }
  }
  for (unsigned char ch : text_utf8) {
    if (ch < 0x20 || ch == 0x7f) return true;
  }
  if (text_utf8.size() > 128) return true;
  *match = SegmentQuery(session, "pinyin_match:" + code + ":" + text_utf8) == "1";
  return true;
}

}  // namespace linux_engine
}  // namespace autoime
