// AutoIME shared-engine client (PLAN-078 T-02 prototype, wired into the TSF
// DLL by T-03). Owns the pipe connection and speaks the protocol in
// protocol.h. No librime dependency: a client never loads rime.dll or opens
// the user dictionary.
#ifndef AUTOIME_ENGINE_CLIENT_H_
#define AUTOIME_ENGINE_CLIENT_H_

#include <cstdint>
#include <string>
#include <vector>

#include <windows.h>

#include "../../core/neural_rank.h"
#include "protocol.h"
#include "programming_vocabulary_store.h"

namespace deployment {
struct PhraseResult;
}

namespace autoime {

struct NeuralJobResult;
enum class LookupKind : uint8_t;

// Mirror of RimeEngine::Snapshot over the wire. Keeping it separate lets the
// prototype and the automated harness compile without the engine adapter.
struct RemoteSnapshot {
  std::string preedit_utf8;
  std::wstring preedit_utf16;
  int preedit_cursor = 0;
  int preedit_sel_start = 0;
  int preedit_sel_end = 0;
  bool is_composing = false;
  std::vector<std::wstring> candidates;
  std::vector<std::wstring> labels;
  std::vector<std::wstring> comments;
  int highlighted = 0;
  int page_no = 0;
  bool is_last_page = true;
  bool segment_available = false;
  bool segment_local = false;
  int segment_prefix_end = 0;
  bool can_forget_highlighted = false;
  // False when the owner no longer holds this session (redeploy/restart).
  bool session_ok = true;
  std::string select_keys;
  uint64_t version = 0;
  std::string commit_preview_utf8;
};

// Per-user object names: the pipe and the singleton mutex are derived from the
// current token's user SID, so one interactive user cannot connect to (or
// replace) another user's engine.
bool CurrentUserSidString(std::string* sid, std::string* error);
bool CurrentUserPipeName(std::wstring* name, std::string* error);
bool CurrentUserMutexName(std::wstring* name, std::string* error);
// Per-user names with an explicit instance suffix (tests, side-by-side
// versions). An empty instance is the default owner.
bool UserPipeName(const std::string& instance, std::wstring* name,
                  std::string* error);
bool UserMutexName(const std::string& instance, std::wstring* name,
                   std::string* error);
// PLAN-078 T-03 follow-up: one owner per USER DATA ROOT, not just per user.
// The default root (%LOCALAPPDATA%\AutoIME\rime) keeps the un-suffixed owner
// (compatible with existing installs); any other root gets a deterministic
// "profile-<hash>" suffix so isolated/alternate profiles never share a
// dictionary or learning with the default profile.
std::string AbsoluteProfilePath(const std::string& path);
bool SameProfilePath(const std::string& left, const std::string& right);
bool ProfileInstanceForUserDir(const std::string& user_dir,
                               std::string* instance, std::string* error);

// PLAN-026 read-only current highlighted candidate result.
enum class AiCandidateStatus : int {
  kUnavailable = 0,
  kComplete = 1,
  kIncomplete = 2,
  kStale = 3,
  kUnsupported = 4,
};

struct AiCandidateRead {
  AiCandidateStatus status = AiCandidateStatus::kUnavailable;
  std::wstring text;
  uint64_t version = 0;
  int highlighted = -1;
  int page_no = 0;
  int learned_count = -1;
  std::string reading;
};

class EngineClient {
 public:
  EngineClient() = default;
  ~EngineClient();
  EngineClient(const EngineClient&) = delete;
  EngineClient& operator=(const EngineClient&) = delete;

  // Connects to `pipe_name` (default: the current user's pipe), retrying until
  // `timeout_ms` expires. A failed connect leaves the client disconnected; the
  // caller falls back to pass-through.
  bool Connect(std::string* error, int timeout_ms = 2000,
               const std::wstring& pipe_name = std::wstring());
  void Close();
  bool connected() const { return pipe_ != INVALID_HANDLE_VALUE; }
  uint16_t server_protocol() const { return server_protocol_; }
  const std::string& engine_version() const { return engine_version_; }
  const std::string& resources_version() const { return resources_version_; }
  const std::string& user_data_dir() const { return user_data_dir_; }
  bool programming_vocabulary_supported() const {
    return (capabilities_ & ipc::kCapabilityProgrammingVocabulary) != 0;
  }

  bool Hello(std::string* error);
  bool ApplyPhrases(const std::string& request_path,
                    const std::string& profile, bool requires_dictionary_apply,
                    deployment::PhraseResult* result, std::string* error);
  bool CreateSession(uint64_t* session, std::string* error);
  bool DestroySession(uint64_t session, std::string* error);
  bool Key(uint64_t session, int keysym, int modifiers, bool* consumed,
           std::string* error);
  bool Context(uint64_t session, RemoteSnapshot* snapshot, std::string* error);
  bool Status(uint64_t session, bool* ascii_mode, bool* disabled,
              std::string* error);
  // P004-F10: `applied` is the owner's answer for whether the engine now
  // reports `value`; false for an unknown session or option.
  bool SetOption(uint64_t session, const std::string& name, bool value,
                 bool* applied, std::string* error);
  bool Select(uint64_t session, int page_index, bool* selected,
              std::string* error, uint64_t version = 0, bool require_complete = false);
  bool ToggleSegment(uint64_t session, uint64_t version, bool* toggled,
                     std::string* error);
  bool Commit(uint64_t session, std::string* text_utf8, bool* has_commit,
              std::string* error, uint64_t* token = nullptr);
  bool Clear(uint64_t session, std::string* error);
  // PLAN-078 T-02 confirmation contract: report a successful host edit, or
  // compensate a failed one by removing the learned entry for (code, text).
  bool Confirm(uint64_t session, std::string* error, uint64_t token = 0,
               bool accepted = true);
  bool Forget(uint64_t session, const std::string& code,
              const std::string& text_utf8, std::string* error);
  bool ForgetLearnedCandidate(uint64_t session, uint64_t version, int index,
                              bool* forgotten, std::string* error);
  // Asks the owner to redeploy resources for `message.user_data_dir`. Returns
  // false when the owner is unreachable (caller may deploy in-process).
  struct DeployResult {
    bool ok = false;
    bool fallback = false;
    bool disabled = false;
    std::string schema;
    std::string version;
    std::string detail;
    std::string error;
  };
  bool Deploy(const std::string& resources_dir, const std::string& user_data_dir,
              DeployResult* result, std::string* error);
  bool Ping(uint64_t* server_ms, std::string* error);
  bool Shutdown(std::string* error);
  // PLAN-005: true when any live owner session is composing, so a profile
  // copy/swap must report busy instead of cancelling the user's input.
  bool ProfileBusy(bool* busy, std::string* error);

  // PLAN-003/PLAN-004: desktop entry and user data, executed by the owner.
  // 1 = 添加到个人词库, 2 = 输入设置.
  bool OpenUi(int kind, std::string* error);
  bool SetEmojiFavorite(const std::string& id, bool add, std::string* saved);
  bool LookupOffline(LookupKind kind, const std::string& code, uint32_t page,
                     std::vector<std::wstring>* items, bool* more);
  bool ReadAiCandidate(uint64_t session, uint64_t version, int highlighted,
                       const std::wstring& expected_text, AiCandidateRead* out,
                       std::string* error);
  // PLAN-025 optional neural reranking. All methods check kCapabilityNeuralRank
  // before sending any new IPC op to an owner.
  bool NeuralContext(uint64_t session, uint8_t clear, const std::string& text,
                     bool* ok, std::string* error);
  bool ReadNeuralPool(uint64_t session, NeuralPool* out, std::string* error);
  bool NeuralSelect(uint64_t session, uint8_t action,
                    const NativeCandidateIdentity& id, NeuralSelectStatus* status,
                    std::string* error);
  bool NeuralPinyinMatch(uint64_t session, const std::string& code,
                         const std::string& text, bool* match, bool* supported,
                         std::string* error);
  bool NeuralRerankRequest(uint64_t session, uint64_t version, uint64_t client_token,
                           NeuralRerankStatus* status, uint64_t* job_id,
                           std::string* error);
  bool NeuralRerankPoll(uint64_t session, uint64_t job_id, uint64_t expected_version,
                        NeuralJobResult* out, std::string* error);
  bool EnglishCandidates(const std::string& prefix, uint32_t page,
                         std::vector<std::wstring>* words, bool* more,
                         std::string* error, uint64_t* revision = nullptr,
                         std::vector<uint8_t>* sources = nullptr);
  // PLAN-029 personal programming vocabulary (capability-gated). These methods
  // never fall back to legacy English messages: an unsupported owner returns
  // false and the host keeps original input/display.
  bool VocabularyObserve(const std::string& word, uint64_t event_id,
                         VocabularyObservation* out, std::string* error);
  bool VocabularyQuery(const std::string& prefix, uint32_t page,
                       VocabularyQueryResult* out, std::string* error);
  bool VocabularyConfirm(const std::string& word, const std::string& query,
                         uint64_t revision, uint64_t confirmation_id,
                         VocabularyConfirmation* out, std::string* error);
  bool VocabularyForget(const std::string& word, bool* removed,
                        uint64_t* revision, std::string* detail,
                        std::string* error);
  bool VocabularyClear(uint64_t* revision, std::string* detail,
                       std::string* error);
  bool VocabularyList(std::vector<ProgrammingVocabularyWord>* out,
                      uint64_t* revision, std::string* detail,
                      std::string* error);
  bool ToggleProgrammerMode(std::string* error);
  bool PersonalAdd(const std::string& text, const std::string& reading,
                   bool* already_present, std::string* detail,
                   std::string* error);
  bool PersonalDelete(const std::string& text, const std::string& reading,
                      int* removed, std::string* detail, std::string* error);
  struct PersonalRecord {
    std::string text;
    std::string reading;
  };
  bool PersonalList(std::vector<PersonalRecord>* out, std::string* error);
  struct SettingsSnapshot {
    bool traditional = false;
    bool full_width = false;
    bool ascii_punct = false;
    bool programmer_mode = false;
    bool programming_vocabulary_learning = false;
    uint32_t generation = 0;
    // P004-F3/F7: sessions the owner knows that do not run the generation
    // above yet (busy with a composition that started under other values).
    uint32_t pending_sessions = 0;
    // P004-F10: values read back from the engine session named in the request
    // (`effective_known` is false for session 0 or an unknown session).
    bool effective_known = false;
    bool effective_traditional = false;
    bool effective_full_width = false;
    bool effective_ascii_punct = false;
    uint32_t applied_generation = 0;
  };
  // `session` = 0: the owner's settings only. With a session id the reply also
  // carries what that session's engine actually reports.
  bool SettingsGet(SettingsSnapshot* out, std::string* error,
                   uint64_t session = 0);
  // `pending_sessions` (F7) receives how many live sessions still wait for the
  // saved generation (busy with a composition started under other values).
  bool SettingsSet(const SettingsSnapshot& in, std::string* detail,
                   uint32_t* generation, std::string* error,
                   uint32_t* pending_sessions = nullptr);

 private:
  bool Transact(ipc::Op op, uint64_t session, const std::string& payload,
                std::string* reply, std::string* error);

  HANDLE pipe_ = INVALID_HANDLE_VALUE;
  uint16_t server_protocol_ = 0;
  uint32_t capabilities_ = 0;
  std::string engine_version_;
  std::string resources_version_;
  std::string user_data_dir_;
};

}  // namespace autoime

#endif  // AUTOIME_ENGINE_CLIENT_H_
