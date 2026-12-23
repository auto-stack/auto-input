// PLAN-025 optional local neural reranking, candidate identity and view binding.
// Cross-platform C++17, default-off and never linked to librime or ORT directly.
#ifndef AUTOIME_CORE_NEURAL_RANK_H_
#define AUTOIME_CORE_NEURAL_RANK_H_

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace autoime {

constexpr uint32_t kNeuralPoolWidth = 20;
constexpr uint32_t kNeuralMaxScan = 200;
constexpr uint32_t kNeuralLuaBatch = 8;
constexpr uint32_t kNeuralContextChars = 64;
constexpr uint32_t kNeuralContextStoreChars = 128;
constexpr uint32_t kNeuralInferTimeoutMs = 50;
constexpr uint32_t kNeuralFirstFrameBudgetMs = 100;
constexpr uint32_t kNeuralPauseThresholdMs = 300;

// Must match the frozen manifest/contract in PLAN-025 and SD-01/SD-02.
enum class NeuralPoolStatus : int32_t {
  kOk = 1,
  kProtectedLocal = 2,
  kEmptyInput = 3,
  kUnsupported = 4,
  kUnavailable = 5,
  kError = 6,
};

enum class NeuralSelectStatus : int32_t {
  kSelected = 1,
  kForgot = 2,
  kStale = 3,
  kIncomplete = 4,
  kProtectedLocal = 5,
  kIdentityMismatch = 6,
  kUnavailable = 7,
  kUnsupported = 8,
};

enum class NeuralRerankStatus : int32_t {
  kPending = 0,
  kReady = 1,
  kDisabled = 2,
  kNotRerankable = 3,
  kStale = 4,
  kTimeout = 5,
  kFailed = 6,
  kMissingOrCorrupt = 7,
  kUnsupported = 8,
  kSuggestionOnly = 9,
};

struct PoolCandidate {
  int32_t abs_index = -1;
  int32_t end_pos = -1;
  int32_t start_pos = 0;
  int32_t learned_count = -1;
  bool covers_input = false;
  bool movable = false;
  std::string protect_reason;
  std::string text;          // UTF-8 display text
  std::string genuine_text;  // UTF-8 dictionary/genuine text
  std::string reading;       // space-separated canonical syllables
  std::string genuine_type;
  std::string outer_type;
  std::string comment;
};

struct ObservedCandidate {
  int32_t abs_index = -1;
  bool covers_input = false;
  std::string text;
  std::string reading;
  std::string genuine_text;
};

struct NeuralPool {
  NeuralPoolStatus status = NeuralPoolStatus::kUnavailable;
  uint64_t version = 0;
  int32_t page_no = 0;
  int32_t highlighted = 0;
  int32_t page_size = 5;
  int32_t input_len = 0;  // byte length of raw input; never log raw input
  uint32_t raw_scanned = 0;
  std::string termination;  // exhausted | pool_full | scan_limit
  bool leader_trusted = false;
  bool has_leader = false;
  PoolCandidate leader;  // absolute menu index 0 candidate (native top1)
  uint32_t movable_count = 0;
  bool rerankable() const { return status == NeuralPoolStatus::kOk && !leader_trusted && movable_count >= 2; }
  std::vector<PoolCandidate> pool;          // <= pool_width covering candidates
  std::vector<ObservedCandidate> observed;  // raw_scanned candidates in scan order
};

// Pure classification matching the pre-registered PLAN-025 freeze rules.
void ClassifyPoolCandidate(PoolCandidate* item, const std::string& input_raw, bool session_local_clean);
bool ParseLuaPoolSlice(const std::string& reply, std::vector<PoolCandidate>* out);
void RefreshNeuralPoolClassification(NeuralPool* pool, const std::string& input_raw,
                                     bool session_local_clean);

struct TargetPoolMetrics {
  int text_rank = 0;    // 1-based text match position among raw_scanned; 0 absent
  int rank = 0;         // 1-based covering match position among raw_scanned; 0 none
  int pool_index = -1;  // index in collected pool; -1 not in pool
  bool movable_target = false;
  std::string group;  // movable_in_pool | protected_or_cannot_move | protected_single | absent_exhausted | not_scanned_limit
  bool top1_hit = false;  // reranked pool[0].text == target when caller compares after rerank
  bool top5_hit = false;
};

// Target is compared ONLY after pool collection/scoring has finished.
TargetPoolMetrics ComputeTargetPoolMetrics(const NeuralPool& pool,
                                           const std::string& target);

std::vector<size_t> RerankedPoolOrder(const NeuralPool& pool,
                                      const std::vector<double>& scores,
                                      double margin = 0.0);

// Session-local, in-memory-only committed context. Never persisted or logged.
class NeuralContextStore {
 public:
  void Append(uint64_t session, const std::string& text_utf8);
  void Clear(uint64_t session);
  void ClearAll();
  std::string Get(uint64_t session) const;
  uint64_t Epoch(uint64_t session) const;

 private:
  mutable std::mutex mu_;
  std::map<uint64_t, std::string> text_;
  std::map<uint64_t, uint64_t> epoch_;
};

struct NativeCandidateIdentity {
  uint64_t version = 0;
  int32_t abs_index = -1;
  int32_t end_pos = -1;
  std::string text;
  std::string reading;
  std::string genuine_text;
};

struct NeuralViewItem {
  NativeCandidateIdentity id;
  bool is_prediction = false;
};

enum class ViewApplyResult {
  kAppliedView = 1,
  kSuggestionOnly = 2,
  kDiscardStale = 3,
};

// Production view-to-native mapping state machine shared by Windows TSF and
// Linux Fcitx5 adapters. Number keys and clicks must resolve through MapSlot
// while a reranked view is active, never through raw display index.
class NeuralViewModel {
 public:
  void BeginRequest(uint64_t request_id, uint64_t source_version,
                    uint64_t generation, uint64_t input_epoch,
                    uint64_t context_epoch, int32_t page_no,
                    int32_t highlighted_view);
  ViewApplyResult Complete(uint64_t request_id, uint64_t source_version,
                           uint64_t context_epoch, uint64_t current_version,
                           uint64_t current_generation,
                           uint64_t current_input_epoch, int32_t current_page_no,
                           int32_t current_highlight_view,
                           const std::vector<NeuralViewItem>& view_items,
                           const NeuralViewItem* late_suggestion,
                           bool suggestion_is_prediction);
  // nullptr means do not select anything on the native page by this index.
  const NeuralViewItem* MapSlot(size_t view_slot, uint64_t current_version,
                                uint64_t current_generation) const;
  const NeuralViewItem* suggestion() const {
    return has_suggestion_ ? &suggestion_ : nullptr;
  }
  const NeuralViewItem* SuggestionFor(uint64_t current_version) const {
    return (has_suggestion_ && suggestion_.id.version == current_version) ? &suggestion_ : nullptr;
  }
  // Places an explicit suggestion into the independent slot without changing
  // current view items or number keys. Ignored when suggestion version differs.
  void SetSuggestionSlot(const NeuralViewItem& item, uint64_t current_version);
  void Invalidate();
  bool active() const { return active_; }
  uint64_t request_id() const { return request_id_; }
  const std::vector<NeuralViewItem>& items() const { return items_; }
  int32_t highlight() const { return highlight_view_; }

 private:
  bool active_ = false;
  bool pending_ = false;
  uint64_t request_id_ = 0;
  uint64_t source_version_ = 0;
  uint64_t generation_ = 0;
  uint64_t input_epoch_ = 0;
  uint64_t context_epoch_ = 0;
  int32_t page_no_ = 0;
  int32_t highlight_view_ = 0;
  std::vector<NeuralViewItem> items_;
  bool has_suggestion_ = false;
  NeuralViewItem suggestion_;
};

// UTF-8 helpers and strict SHA-256 / manifest / vocab / model meta helpers.
std::vector<std::string> NeuralUtf8Chars(const std::string& utf8);
size_t NeuralUtf8CharCount(const std::string& utf8);
bool Sha256FileHex(const std::string& path, uintmax_t* bytes_out,
                   std::string* sha256_upper, std::string* error);
bool ReadSmallFile(const std::string& path, std::string* out, size_t max_bytes = 4u << 20);

struct NeuralModelSpec {
  std::string model_id;  // "8m" or "25m"
  std::string model_path;
  std::string vocab_path;
  std::string meta_path;
  uint32_t layers = 0, heads = 0, head_dim = 0, width = 0;
  uint32_t context_chars = 64;
  int64_t bos = 2, unk = 1;
  bool self_normalized = false;
  double margin = 0.0;
};

enum class NeuralModelInspect {
  kReady = 0,
  kDisabled = 1,          // no model configured
  kMissing = 2,           // file not found or missing companion file
  kCorrupt = 3,           // size or sha256 mismatch, or malformed json
  kManifestMissing = 4,   // neural-model.json absent or invalid
};

// Resolves model + companion vocab/meta next to model_path, verifies sizes and
// SHA-256 against manifest_json_path ("neural-model.json"). Checks meta fields
// (layers, heads, head_dim, width, context_chars, bos, unk) against JSON content.
NeuralModelInspect InspectNeuralModel(const std::string& manifest_json_path,
                                      const std::string& model_path,
                                      NeuralModelSpec* out,
                                      std::string* detail);

// Pure pinyin/prediction contract (owner/engine verifies exact pinyin via Rime).
bool IsPlainPinyinInput(const std::string& raw_input);
bool IsCleanPredictionText(const std::string& text_utf8, size_t min_chars = 2);
bool IsPredictionDuplicate(const std::string& text_utf8, const std::string& genuine_text,
                           const NeuralPool& pool);
bool PredictionEligible(bool capability_neural_rank, bool enabled_setting,
                        bool segment_or_sensitive, uint32_t pause_ms,
                        const std::string& committed_context_utf8,
                        const std::string& raw_input_pinyin,
                        bool pinyin_exact_match, bool version_current);

// Compact helpers used by manifest and vocab.json parsing (strict on shape).
bool ParseJsonTokensArray(const std::string& json, std::vector<std::string>* tokens);
bool ExtractJsonInt(const std::string& json, const std::string& key, int64_t* value);

}  // namespace autoime

#endif  // AUTOIME_CORE_NEURAL_RANK_H_
