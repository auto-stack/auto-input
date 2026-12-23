// PLAN-025 cross-platform background rerank job center (owner-side only touches
// Rime sessions on the owner thread; this worker only sees copied strings).
#ifndef AUTOIME_CORE_NEURAL_JOB_H_
#define AUTOIME_CORE_NEURAL_JOB_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "neural_ort.h"
#include "neural_rank.h"

namespace autoime {

struct NeuralViewCandidate {
  NativeCandidateIdentity id;
  bool is_prediction = false;
};

struct NeuralJobResult {
  NeuralRerankStatus status = NeuralRerankStatus::kPending;
  uint64_t job_id = 0;
  double score_ms = 0.0;      // model inference wall time
  double job_ms = 0.0;        // enqueue-to-completion wall time
  uint64_t source_version = 0; // pool/snapshot version the job was built from
  std::string detail;         // fixed reason code only
  std::vector<NeuralViewCandidate> view;   // ordered pool items (reordered or native)
  bool has_suggestion = false;
  NeuralViewCandidate suggestion;
};

class NeuralJobCenter {
 public:
  using ScorerFactory = std::function<std::unique_ptr<NeuralScorer>(std::string*)>;

  NeuralJobCenter();
  ~NeuralJobCenter();
  NeuralJobCenter(const NeuralJobCenter&) = delete;
  NeuralJobCenter& operator=(const NeuralJobCenter&) = delete;

  void Configure(const std::string& manifest_path, const std::string& model_path,
                 const std::string& ort_lib_path, uint32_t timeout_ms);
  // Test seam: deterministic in-process scorer without ORT. Clears model config
  // requirement unless test sets fake_enabled=false. Pass nullptr to clear.
  void SetScorerFactoryForTests(ScorerFactory factory);
  void Shutdown();
  size_t ActiveWorkerCount() const;

  uint64_t Submit(uint64_t session_key, uint64_t client_token,
                  const NeuralPool& pool, const std::string& context_text);
  // Non-blocking lookup of a completed job's result. Jobs that were superseded
  // before running report kStale.
  bool Poll(uint64_t job_id, NeuralJobResult* out) const;
  // Session- and version-bound poll used by RPC servers. session_key=0 or
  // expected_version=0 disables that specific check (direct in-process users).
  bool PollForSession(uint64_t job_id, uint64_t session_key,
                      uint64_t expected_version, NeuralJobResult* out) const;
  // Configured enable check: true when fake factory or model_path configured.
  bool configured() const;

 private:
  struct JobRecord;
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace autoime

#endif  // AUTOIME_CORE_NEURAL_JOB_H_
