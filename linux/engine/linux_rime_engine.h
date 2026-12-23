// AutoInput Linux - native UTF-8 librime adapter (PLAN-021).
#ifndef AUTOIME_LINUX_RIME_ENGINE_H_
#define AUTOIME_LINUX_RIME_ENGINE_H_

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <rime_api.h>

#include "neural_rank.h"
#include "offline_lookup.h"
#include "user_settings.h"

namespace autoime {
namespace linux_engine {

struct Utf8Snapshot {
  std::string preedit;
  int preedit_cursor = 0;      // UTF-8 byte offset
  int preedit_sel_start = 0;   // UTF-8 byte offset
  int preedit_sel_end = 0;     // UTF-8 byte offset
  bool is_composing = false;
  std::vector<std::string> candidates;
  std::vector<std::string> labels;
  std::vector<std::string> comments;
  int highlighted = 0;
  int page_no = 0;
  bool is_last_page = true;
  std::string select_keys;
  uint64_t version = 0;
  std::string commit_preview;
  bool segment_available = false;
  bool segment_local = false;
  int segment_prefix_end = 0;  // UTF-8 byte offset in preedit
  bool can_forget_highlighted = false;
};

struct EngineStatus {
  bool ascii_mode = false;
  bool disabled = false;
};

class LinuxRimeEngine {
 public:
  LinuxRimeEngine() = default;
  ~LinuxRimeEngine();
  LinuxRimeEngine(const LinuxRimeEngine&) = delete;
  LinuxRimeEngine& operator=(const LinuxRimeEngine&) = delete;

  void SetExeDir(const std::string& exe_dir) { exe_dir_ = exe_dir; }
  void SetPaths(const std::string& resources_dir,
                const std::string& user_data_dir,
                const std::string& shared_data_dir = std::string(),
                const std::string& runtime_dir = std::string()) {
    resources_override_ = resources_dir;
    user_override_ = user_data_dir;
    shared_override_ = shared_data_dir;
    runtime_override_ = runtime_dir;
  }
  void SetSettingsPath(const std::string& path) {
    settings_cache_ = UserSettingsCache(path);
    settings_path_override_ = path;
  }

  bool EnsureReady(std::string* error);
  bool Redeploy(std::string* error);
  void Finalize();

  bool ready() const { return ready_; }
  bool disabled() const { return disabled_; }
  bool fallback() const { return fallback_; }
  const std::string& schema() const { return schema_; }
  const std::string& resources_version() const { return resources_version_; }
  const std::string& user_data_dir() const { return user_dir_; }
  const std::string& resources_dir() const { return resources_dir_; }
  const std::string& shared_data_dir() const { return shared_dir_; }
  const std::string& settings_path() const { return settings_path_; }

  uintptr_t CreateSession();
  void DestroySession(uintptr_t session);
  bool HasSession(uintptr_t session);

  bool ProcessKey(uintptr_t session, int keysym, int modifiers);
  bool GetContext(uintptr_t session, Utf8Snapshot* out);
  EngineStatus GetStatus(uintptr_t session);
  bool SetOption(uintptr_t session, const char* name, bool value);
  bool SelectCandidateOnPage(uintptr_t session, size_t page_index,
                             uint64_t version, bool require_complete = false);
  bool ConsumeCommit(uintptr_t session, std::string* utf8, uint64_t* token);
  bool ConfirmCommit(uintptr_t session, uint64_t token, bool accepted);
  bool ForgetCommit(uintptr_t session, const std::string& text_utf8);
  void Clear(uintptr_t session);

  bool ToggleSegment(uintptr_t session, uint64_t version = 0);
  bool ForgetLearnedCandidate(uintptr_t session, size_t page_index,
                              uint64_t version);
  bool LookupOffline(LookupKind kind, const std::string& code, uint32_t page,
                     std::vector<std::string>* items, bool* more);

  void SyncSettingsIfIdle(uintptr_t session);
  int LearnedCommitCount(uintptr_t session, const std::string& reading,
                         const std::string& text);
  // PLAN-025 optional neural reranking (locks internal mutex once per call).
  bool EnumerateNeuralPool(uintptr_t session, NeuralPool* out);
  bool NeuralSetContext(uintptr_t session, bool clear, const std::string& text_utf8);
  std::string NeuralContextText(uintptr_t session);
  uint64_t NeuralContextEpoch(uintptr_t session);
  bool SelectNeuralCandidate(uintptr_t session, uint8_t action,
                             const NativeCandidateIdentity& id,
                             NeuralSelectStatus* status);
  bool VerifyNeuralPredictionPinyin(uintptr_t session, const std::string& code,
                                    const std::string& text_utf8, bool* match);

 private:
  struct SegmentPart {
    size_t end = 0;
    std::string reading;
    std::string text;
    std::string display;
  };
  struct SegmentSession {
    bool auto_commit = false;
    size_t local_end = 0;
    std::vector<SegmentPart> parts;
    size_t locked_end() const {
      return parts.empty() ? 0 : parts.back().end;
    }
  };
  struct SegmentCommit {
    SegmentPart word;
    uint64_t token = 0;
    bool consumed = false;
  };
  struct PendingCommit {
    uint64_t token = 0;
    std::string code;
    std::string text;
  };
  struct LiteralComposition {
    std::string text;
    size_t caret = 0;
    bool committed = false;
  };

  bool InitializeLocked(bool force_full_check, std::string* error);
  void ShutdownRimeLocked();
  void WriteDefaultCustomYaml(const std::string& primary_schema) const;
  bool ToggleSegmentLocked(uintptr_t session, uint64_t version);
  bool StartLiteralComposition(uintptr_t session, int keysym);
  bool ProcessLiteralKey(uintptr_t session, LiteralComposition& literal,
                         int keysym);
  std::string SegmentQuery(uintptr_t session, const std::string& request);
  size_t SegmentBoundary(uintptr_t session);
  bool QuerySegmentState(uintptr_t session, bool* available, bool* local,
                         int* prefix_end, bool* can_forget);
  SegmentPart SegmentCandidate(uintptr_t session, size_t page_index);
  bool SelectSegmentCandidate(uintptr_t session, size_t page_index);
  void EndSegment(uintptr_t session, bool clear);
  bool CandidateCoversInput(uintptr_t session, size_t page_index);
  bool NeuralSessionLocalClean(uintptr_t session) const;
  bool EnumerateNeuralPoolLocked(uintptr_t session, NeuralPool* out);
  bool SelectNeuralCandidateLocked(uintptr_t session, uint8_t action,
                                   const NativeCandidateIdentity& id,
                                   NeuralSelectStatus* status);
  void ApplySettingsToSession(uintptr_t session, const UserSettings& s);

  RimeApi* api_ = nullptr;
  bool setup_done_ = false;
  bool ready_ = false;
  bool disabled_ = false;
  bool fallback_ = false;
  std::string exe_dir_;
  std::string resources_override_;
  std::string user_override_;
  std::string shared_override_;
  std::string runtime_override_;
  std::string settings_path_override_;
  std::string settings_path_;
  std::string resources_dir_;
  std::string user_dir_;
  std::string shared_dir_;
  std::string runtime_dir_;
  std::string schema_;
  std::string resources_version_;

  UserSettingsCache settings_cache_;
  OfflineLookupCache offline_lookup_;
  NeuralContextStore neural_contexts_;
  std::mutex mutex_;
  std::unordered_map<uintptr_t, uint64_t> snapshot_versions_;
  std::unordered_map<uintptr_t, uint32_t> session_settings_gen_;
  std::unordered_map<uintptr_t, PendingCommit> pending_commits_;
  std::unordered_map<uintptr_t, std::string> last_codes_;
  std::unordered_map<uintptr_t, SegmentSession> segment_sessions_;
  std::unordered_map<uintptr_t, SegmentCommit> segment_commits_;
  std::unordered_map<uintptr_t, LiteralComposition> literal_compositions_;
};

bool EnglishPunctuationText(int keysym, int modifiers, std::string* utf8);

}  // namespace linux_engine
}  // namespace autoime

#endif  // AUTOIME_LINUX_RIME_ENGINE_H_
