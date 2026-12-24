// AutoIME - narrow librime adapter (PLAN-069 T-03, PLAN-070 T-04).
// Wraps session create / key press / context snapshot / commit / destroy and
// owns resource deployment: the shipped resources are copied into AutoIME's
// private user dir, compiled there, and validated before the IME reports
// ready. A failed new resource set falls back to the last known-good set, then
// to the Luna schema, then to keyboard pass-through.
//
// The DLL starts initialization on a worker thread so the first key press never
// waits for dictionary compilation; until ready every key passes through.
#ifndef AUTOIME_RIME_ENGINE_H_
#define AUTOIME_RIME_ENGINE_H_

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <windows.h>

#include "../engine/engine_client.h"
#include "../probe/rime_api.h"
#include "../../core/neural_rank.h"
#include "offline_lookup.h"

class RimeEngine {
 public:
  RimeEngine() = default;
  ~RimeEngine();
  RimeEngine(const RimeEngine&) = delete;
  RimeEngine& operator=(const RimeEngine&) = delete;

  // Read on the same serialized path as local maintenance and session calls.
  uint64_t session_epoch() const { return session_epoch_; }

  struct Snapshot {
    std::string preedit_utf8;       // composition preedit
    std::wstring preedit_utf16;     // same text for the candidate window
    int preedit_cursor = 0;         // UTF-16 units, from the engine cursor
    int preedit_sel_start = 0;      // UTF-16; == cursor when no selection
    int preedit_sel_end = 0;
    bool is_composing = false;
    // Candidates of the CURRENT page only, with the engine's real labels.
    std::vector<std::wstring> candidates;  // UTF-16 for GDI (current page)
    std::vector<std::wstring> labels;      // parallel to candidates
    std::vector<std::wstring> comments;    // parallel to candidates
    int highlighted = 0;                   // page-relative
    int page_no = 0;
    bool is_last_page = true;
    std::string select_keys;
    uint64_t version = 0;  // bumps per snapshot; stale clicks compare
    std::string commit_preview_utf8;
    bool segment_available = false;
    bool segment_local = false;
    int segment_prefix_end = 0;  // UTF-16 units in preedit
    bool can_forget_highlighted = false;
  };

  // Directory of the AutoIME DLL/EXE (used to locate <dir>\resources).
  void SetModuleDir(const std::string& module_dir) { module_dir_ = module_dir; }
  // PLAN-078 T-03: shared-engine client mode. The per-user autoime_engine.exe
  // owns librime and the user dictionary; this adapter forwards every session
  // operation over the local pipe and never loads rime.dll or opens the user
  // database. EnsureReady/StartAsync then mean "connect, or start the owner and
  // connect"; a failed owner leaves the engine not-ready (keyboard pass-through)
  // and is retried on the next attempt, never falling back to an in-process
  // dictionary owner.
  void SetRemote(bool remote) { remote_ = remote; }
  bool remote() const { return remote_; }
  // Owner executable override (default <module_dir>\autoime_engine.exe).
  void SetEngineExe(const std::string& path) { engine_exe_override_ = path; }
  // Instance suffix for the per-user pipe/mutex (isolated tests and staged
  // upgrades). Empty means the default owner.
  void SetRemoteInstance(const std::string& instance) {
    remote_instance_ = instance;
  }
  // Gracefully stops the connected owner (install/upgrade, tests). Other hosts
  // reconnect to the next owner; learnings are finalized first.
  bool ShutdownOwner(std::string* error);
  // PLAN-078 T-02 confirmation contract, forwarded to the owner.
  bool ConfirmCommit(uintptr_t session, uint64_t token = 0, bool accepted = true);
  bool ForgetCommit(uintptr_t session, const std::string& text_utf8);
  // PLAN-003/PLAN-004: ask the owner to open one of its windows (1 = 添加到个人
  // 词库, 2 = 输入设置). False when no owner is connected or the owner has no
  // UI thread to show it (P003-F12).
  bool OpenUi(int kind);
  bool SetEmojiFavorite(const std::string& id, bool add, std::string* saved);
  // Owner resource query; true with no items means a successful empty result.
  // Empty code probes resource availability. Does not require a session.
  bool LookupOffline(autoime::LookupKind kind, const std::string& code,
                     uint32_t page, std::vector<std::wstring>* items, bool* more);
  bool EnglishCandidates(const std::string& prefix, uint32_t page,
                         std::vector<std::wstring>* words, bool* more,
                         uint64_t* revision = nullptr,
                         std::vector<uint8_t>* sources = nullptr);
  bool VocabularyObserve(const std::string& word, uint64_t event_id,
                         autoime::VocabularyObservation* out);
  bool VocabularyConfirm(const std::string& word, const std::string& query,
                         uint64_t revision, uint64_t confirmation_id,
                         autoime::VocabularyConfirmation* out);
  bool ProgrammingVocabularySupported();
  bool ToggleProgrammerMode();
  // PLAN-003 review F3: adopt an owner connection the caller made. The engine
  // works in remote mode against it (sessions, keys, reading probes) and never
  // starts another owner; `client` must have completed Hello.
  void AttachClient(std::unique_ptr<autoime::EngineClient> client);

  // Maintenance level of the last start (PLAN-003 review F5; fixture
  // evidence): 0 none, 1 non-full (the build stamp matched every input),
  // 2 full (something differed or was missing, or validation failed).
  enum MaintenanceLevel { kMaintenanceNone = 0, kMaintenanceNonFull = 1, kMaintenanceFull = 2 };
  int LastMaintenance() const;
  // Explicit overrides (headless deploy tool / tests).
  void SetPaths(const std::string& resources_dir,
                const std::string& user_data_dir) {
    resources_override_ = resources_dir;
    user_override_ = user_data_dir;
  }

  // Loads rime.dll, deploys and initializes once. Safe to call repeatedly;
  // returns false with a diagnosable message when the engine is unusable.
  bool EnsureReady(std::string* error);
  // Re-runs resource deployment in this process (owner-side reload). Only used
  // by the owner; sessions are discarded.
  bool Redeploy(std::string* error);
  // Initialization/deployment on a worker thread (TSF activation path).
  void StartAsync();
  // Joins the worker and finalizes the engine (process teardown).
  void Shutdown();

  bool ready() const { return ready_.load(); }
  bool disabled() const { return disabled_.load(); }
  bool fallback() const { return fallback_.load(); }
  bool deploying() const { return started_.load() && !finished_.load(); }
  const std::string& deployment_version() const { return deployment_version_; }
  const std::string& deployment_detail() const { return deployment_detail_; }
  std::string grammar_state() const { return grammar_state_; }
  std::string grammar_detail() const { return grammar_detail_; }


  const std::string& dll_path() const { return dll_path_; }
  // Directory this engine uses. Before the first EnsureReady it is the
  // explicit override (headless tools start librime lazily; a transaction on
  // a not-yet-started engine must still address the right profile, never a
  // relative path - PLAN-003 review F5).
  std::string user_data_dir() const {
    return user_data_dir_.empty() ? user_override_ : user_data_dir_;
  }
  const std::string& resources_dir() const { return resources_dir_; }
  const std::string& shared_data_dir() const { return shared_data_dir_; }
  const std::string& schema() const { return schema_; }

  uintptr_t CreateSession();
  bool VerifyPhrases(const std::string& verify_file, std::string* error,
                     bool literal_text = false);
  void DestroySession(uintptr_t session);

  // Sends one key with its modifier mask; returns true when Rime consumed it.
  // With English punctuation configured, a punctuation key Rime declines is
  // committed by the adapter instead (PLAN-004 F1/F5, see
  // EnglishPunctuationText), so the caller never has to insert it.
  bool ProcessKey(uintptr_t session, int keysym, int modifiers);
  bool ToggleSegment(uintptr_t session, uint64_t version = 0);
  // Reads the composition context; false when the engine call fails.
  bool GetContext(uintptr_t session, Snapshot* out);
  // Reports schema mode flags (ascii/disabled). False when unavailable.
  bool GetStatus(uintptr_t session, bool* ascii_mode, bool* disabled);
  // Runtime option switch (e.g. "ascii_mode"). Returns whether the engine now
  // reports the requested value (P004-F10): false when the session is gone,
  // the connection failed or the engine kept the previous value.
  bool SetOption(uintptr_t session, const char* option, bool value);
  // Reads an option back from the engine (the effective value, P004-F10).
  // False when it cannot be read; owner-side only for now (the wire protocol
  // carries the three output options through kSettingsGet).
  bool GetOption(uintptr_t session, const char* option, bool* value);
  // Returns the pending commit text ("" when none) and consumes it.
  std::string TakeCommit(uintptr_t session, bool* has_commit,
                         bool* is_literal = nullptr, uint64_t* token = nullptr);
  void ClearComposition(uintptr_t session);
  // Selects by PAGE-LOCAL index (candidate window click).
  bool SelectCandidateOnPage(uintptr_t session, size_t page_index,
                             uint64_t version = 0, bool require_complete = false);
  // Read-only coverage of a candidate on the current native page.
  bool CandidateCoversInput(uintptr_t session, size_t page_index);
  // PLAN-026: shared-owner read-only current highlighted candidate query.
  // Never selects a candidate, never clears a composition and never learns.
  // Returns false only on transport/IPC failure; out->status carries business state.
  bool ReadCompleteCandidate(uintptr_t session, uint64_t expected_version,
                             int expected_highlight,
                             const std::wstring& expected_text,
                             autoime::AiCandidateRead* out);
  // Local read-only librime input buffer; empty in remote mode (PLAN-024).
  std::string RawInput(uintptr_t session);
  void SelectCandidate(uintptr_t session, size_t index);
  // Removes the user-dictionary entry behind a page candidate (PLAN-078 T-02:
  // the compensating action when the host failed to insert an already
  // committed text). False when librime has no such entry or API.
  bool DeleteCandidateOnPage(uintptr_t session, size_t page_index);
  bool ForgetLearnedCandidate(uintptr_t session, size_t page_index, uint64_t version);
  // Reads an exact native user-dictionary record. A missing/tombstoned entry
  // returns -1, while a zero-count native contribution returns 0.
  int LearnedCommitCount(uintptr_t session, const std::string& reading,
                         const std::string& text);

  // PLAN-025 optional neural reranking. Local methods run inside the owner (or
  // isolated local probe) and never change page/highlight/version on read.
  bool EnumerateNeuralPool(uintptr_t session, autoime::NeuralPool* out);
  // clear=true clears session context; otherwise appends confirmed text.
  // Remote sends kNeuralContext when owner advertises kCapabilityNeuralRank.
  bool NeuralSetContext(uintptr_t session, bool clear, const std::string& text_utf8);
  std::string NeuralContextText(uintptr_t session);       // local/owner only
  uint64_t NeuralContextEpoch(uintptr_t session);         // local/owner only
  // action: 1 native select by identity, 2 forget learned contribution of that
  // exact native candidate identity. Never selects by display index.
  bool SelectNeuralCandidate(uintptr_t session, uint8_t action,
                             const autoime::NativeCandidateIdentity& id,
                             autoime::NeuralSelectStatus* status);
  bool VerifyNeuralPredictionPinyin(uintptr_t session, const std::string& code,
                                    const std::string& text_utf8, bool* match);
  bool NeuralRerankRequest(uintptr_t session, uint64_t version, uint64_t client_token,
                           autoime::NeuralRerankStatus* status, uint64_t* job_id);
  bool NeuralRerankPoll(uintptr_t session, uint64_t job_id, uint64_t expected_version,
                        autoime::NeuralJobResult* out);

 private:
  struct LiteralComposition {
    std::string text;
    size_t caret = 0;
    bool committed = false;
  };
  struct SegmentPart {
    size_t end = 0;
    std::string display;
    std::string text;
    std::string reading;
  };
  struct SegmentSession {
    size_t local_end = 0;
    bool auto_commit = true;
    std::vector<SegmentPart> parts;

    size_t locked_end() const { return parts.empty() ? 0 : parts.back().end; }
  };
  struct SegmentCommit {
    SegmentPart word;
    uint64_t token = 0;
    ULONGLONG expires = 0;
    bool delivered = false;
  };
  std::string SegmentQuery(uintptr_t session, const std::string& request);
  size_t SegmentBoundary(uintptr_t session);
  bool EnumerateNeuralPoolLocal(uintptr_t session, autoime::NeuralPool* out);
  bool SelectNeuralCandidateLocal(uintptr_t session, uint8_t action,
                                  const autoime::NativeCandidateIdentity& id,
                                  autoime::NeuralSelectStatus* status);
  bool NeuralSessionLocalClean(uintptr_t session) const;
  bool SelectSegmentCandidate(uintptr_t session, size_t page_index);
  SegmentPart SegmentCandidate(uintptr_t session, size_t page_index);
  void EndSegment(uintptr_t session, bool clear);
  void ReadSegmentBinding();
  bool StartLiteralComposition(uintptr_t session, int keysym);
  bool ProcessLiteralKey(uintptr_t session, LiteralComposition& literal,
                         int keysym);
  // Commits the text of a punctuation key that librime declined under
  // `ascii_punct` (PLAN-004 F1/F5). True when the key was such a key.
  bool SupplyEnglishPunctuation(uintptr_t session, int keysym, int modifiers);

  bool LoadDll(std::string* error);
  void WriteDefaultCustomYaml() const;
  bool InitializeAndMaintain(int maintenance);
  std::string RimeVersion() const;
  bool ValidateSchema(const std::string& expected, std::string* actual);
  void FinalizeEngine();
  void CommitResources();
  bool RollbackResources();
  static std::string EnvOr(const char* env, const std::string& fallback);

  // Shared-engine client helpers (PLAN-078 T-03).
  bool EnsureRemoteReady(std::string* error);
  bool ResolvePaths(std::string* error);
  bool ResolveOwnerExe(std::string* path);
  bool StartOwner(const std::string& exe, std::string* error);
  bool RemoteFailed(const std::string& what, const std::string& error);

  std::mutex init_mutex_;
  std::atomic<bool> ready_{false};
  std::atomic<bool> disabled_{false};
  std::atomic<bool> fallback_{false};
  std::atomic<bool> started_{false};
  std::atomic<bool> finished_{false};
  std::thread worker_;
  std::atomic<int> last_maintenance_{0};

  RimeApi* api_ = nullptr;
  uint64_t session_epoch_ = 0;
  std::unordered_map<uintptr_t, LiteralComposition> literal_compositions_;
  std::unordered_map<uintptr_t, SegmentSession> segment_sessions_;
  std::unordered_map<uintptr_t, SegmentCommit> segment_commits_;
  std::unordered_map<uintptr_t, uint64_t> snapshot_versions_;
  autoime::NeuralContextStore neural_contexts_;
  int segment_key_ = 0xff09;
  // Text the adapter committed itself for a session (English punctuation),
  // merged with the librime commit of the same key; served before librime's.
  std::unordered_map<uintptr_t, std::string> adapter_commits_;
  HMODULE module_ = nullptr;
  std::string dll_path_;
  std::string shared_data_dir_;
  autoime::OfflineLookupCache offline_lookup_;
  std::string user_data_dir_;
  std::string resources_dir_;
  std::string module_dir_;
  std::string resources_override_;
  std::string user_override_;
  std::string schema_ = "luna_pinyin_simp";
  std::string schema_override_;
  std::string deployment_version_;
  std::string deployment_detail_;
  std::string grammar_state_ = "disabled";
  std::string grammar_detail_ = "disabled";
  // Shared-engine state (PLAN-078 T-03).
  bool remote_ = false;
  std::string engine_exe_override_;
  std::string remote_instance_;
  std::string owner_exe_;
  std::unique_ptr<autoime::EngineClient> client_;
  std::mutex start_mutex_;
  std::mutex client_mutex_;
};

#endif  // AUTOIME_RIME_ENGINE_H_
