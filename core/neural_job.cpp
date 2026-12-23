#include "neural_job.h"

#include <chrono>
#include <deque>

namespace autoime {
namespace {
using Clock = std::chrono::steady_clock;
}  // namespace

struct NeuralJobCenter::JobRecord {
  uint64_t job_id = 0;
  uint64_t session_key = 0;
  uint64_t client_token = 0;
  bool superseded = false;
  bool done = false;
  Clock::time_point enqueued_at = Clock::now();
  NeuralPool pool;
  std::string context_text;
  NeuralJobResult result;
};

struct NeuralJobCenter::State {
  mutable std::mutex mu;
  std::mutex scorer_mu;
  std::condition_variable cv;
  std::deque<std::shared_ptr<JobRecord>> queue;
  std::map<uint64_t, std::shared_ptr<JobRecord>> jobs;
  uint64_t next_id = 0;
  bool stopping = false;
  std::thread worker;
  std::atomic<size_t> active_workers{0};

  std::string manifest_path, model_path, ort_lib_path;
  uint32_t timeout_ms = kNeuralInferTimeoutMs;
  bool has_model_config = false;
  bool scorer_attempted = false;
  std::unique_ptr<NeuralScorer> scorer;
  std::string spec_detail;
  ScorerFactory fake_factory;
  std::unique_ptr<NeuralScorer> fake_scorer;
};

NeuralJobCenter::NeuralJobCenter() : state_(std::make_shared<State>()) {
  State* s = state_.get();
  s->worker = std::thread([s] {
    while (true) {
      std::shared_ptr<JobRecord> job;
      {
        std::unique_lock<std::mutex> lock(s->mu);
        s->cv.wait(lock, [&] { return s->stopping || !s->queue.empty(); });
        if (s->stopping) return;
        job = s->queue.front();
        s->queue.pop_front();
        if (job->superseded) {
          job->result.job_id = job->job_id;
          job->result.source_version = job->pool.version;
          job->result.status = NeuralRerankStatus::kStale;
          job->result.detail = "superseded-before-run";
          job->done = true;
          continue;
        }
        if (!job->pool.rerankable()) {
          job->result.job_id = job->job_id;
          job->result.source_version = job->pool.version;
          job->result.status = NeuralRerankStatus::kNotRerankable;
          job->result.detail = "pool-not-rerankable";
          job->result.job_ms = std::chrono::duration<double, std::milli>(
              Clock::now() - job->enqueued_at).count();
          job->done = true;
          continue;
        }
      }

      NeuralJobResult result;
      result.job_id = job->job_id;
      result.source_version = job->pool.version;
      std::vector<double> movable_scores;
      std::vector<std::string> movable_texts;
      std::vector<size_t> movable_slots;
      for (size_t i = 0; i < job->pool.pool.size(); ++i) {
        if (job->pool.pool[i].movable) {
          movable_slots.push_back(i);
          movable_texts.push_back(job->pool.pool[i].text);
        }
      }

      bool scored = false;
      double score_ms = 0.0;
      std::string code;
      uint32_t timeout_budget = kNeuralInferTimeoutMs;
      NeuralScorer* scorer_ptr = nullptr;
      bool model_missing_or_corrupt = false;

      {
        bool stopping_now = false;
        {
          std::lock_guard<std::mutex> mlock(s->mu);
          timeout_budget = s->timeout_ms;
          stopping_now = s->stopping;
        }
        if (stopping_now) break;
        std::lock_guard<std::mutex> lock(s->scorer_mu);
        if (s->fake_factory) {
          if (!s->fake_scorer) s->fake_scorer = s->fake_factory(&code);
          scorer_ptr = s->fake_scorer.get();
          model_missing_or_corrupt = !scorer_ptr;
        } else if (s->has_model_config) {
          if (!s->scorer_attempted) {
            s->scorer_attempted = true;
            NeuralModelSpec spec;
            std::string detail;
            const NeuralModelInspect inspect = InspectNeuralModel(
                s->manifest_path, s->model_path, &spec, &detail);
            if (inspect == NeuralModelInspect::kReady) {
              auto cand = std::make_unique<OnnxNeuralScorer>(spec, s->ort_lib_path);
              std::string init_code;
              if (cand->Initialize(&init_code)) {
                s->scorer = std::move(cand);
                detail = "verified-loaded";
              } else {
                detail = init_code;
              }
            }
            s->spec_detail = detail.empty() ? "inspect-failed" : detail;
          }
          scorer_ptr = s->scorer.get();
          code = s->spec_detail;
          model_missing_or_corrupt = !scorer_ptr;
        }
        if (scorer_ptr && job->pool.rerankable()) {
          s->active_workers.fetch_add(1);
          scored = scorer_ptr->Score(movable_texts, job->context_text, timeout_budget,
                                     &score_ms, &movable_scores, &code);
          s->active_workers.fetch_sub(1);
        }
      }
      if (!scorer_ptr) {
        result.status = (s->has_model_config || model_missing_or_corrupt)
                            ? NeuralRerankStatus::kMissingOrCorrupt
                            : NeuralRerankStatus::kDisabled;
        result.detail = code.empty() ? "scorer-unavailable" : code;
      } else if (!job->pool.rerankable()) {
        result.status = NeuralRerankStatus::kNotRerankable;
        result.detail = "pool-not-rerankable";
      } else {
        if (!scored) {
          result.status = (code == "timeout") ? NeuralRerankStatus::kTimeout : NeuralRerankStatus::kFailed;
          result.detail = code;
        } else {
          std::vector<double> full_scores(job->pool.pool.size(), 0.0);
          for (size_t k = 0; k < movable_slots.size() && k < movable_scores.size(); ++k)
            full_scores[movable_slots[k]] = movable_scores[k];
          const std::vector<size_t> order = RerankedPoolOrder(job->pool, full_scores, 0.0);
          result.view.reserve(order.size());
          for (size_t idx : order) {
            const PoolCandidate& c = job->pool.pool[idx];
            NeuralViewCandidate vc;
            vc.id.version = job->pool.version;
            vc.id.abs_index = c.abs_index;
            vc.id.end_pos = c.end_pos;
            vc.id.text = c.text;
            vc.id.reading = c.reading;
            vc.id.genuine_text = c.genuine_text;
            result.view.push_back(std::move(vc));
          }
          result.score_ms = score_ms;
          result.status = NeuralRerankStatus::kReady;
          result.detail = "ok";
          result.has_suggestion = !result.view.empty() &&
                                  result.view[0].id.text != job->pool.pool.front().text;
          if (result.has_suggestion) result.suggestion = result.view[0];
        }
      }
      const double job_ms = std::chrono::duration<double, std::milli>(
          Clock::now() - job->enqueued_at).count();
      std::lock_guard<std::mutex> lock(s->mu);
      result.job_ms = job_ms;
      job->result = std::move(result);
      job->done = true;
    }
  });
}

NeuralJobCenter::~NeuralJobCenter() { Shutdown(); }

void NeuralJobCenter::Shutdown() {
  State* s = state_.get();
  {
    std::lock_guard<std::mutex> lock(s->mu);
    if (s->stopping) return;
    s->stopping = true;
    s->queue.clear();
    for (auto& kv : s->jobs) kv.second->superseded = true;
  }
  s->cv.notify_all();
  if (s->worker.joinable()) s->worker.join();
  std::lock_guard<std::mutex> lock(s->mu);
  std::lock_guard<std::mutex> slock(s->scorer_mu);
  s->scorer.reset();
  s->fake_scorer.reset();
}

size_t NeuralJobCenter::ActiveWorkerCount() const {
  return state_->active_workers.load();
}

void NeuralJobCenter::Configure(const std::string& manifest_path,
                                const std::string& model_path,
                                const std::string& ort_lib_path,
                                uint32_t timeout_ms) {
  State* s = state_.get();
  std::lock_guard<std::mutex> lock(s->mu);
  std::lock_guard<std::mutex> slock(s->scorer_mu);
  if (s->stopping) return;
  s->manifest_path = manifest_path;
  s->model_path = model_path;
  s->ort_lib_path = ort_lib_path;
  s->timeout_ms = timeout_ms;
  s->has_model_config = !model_path.empty();
  s->scorer_attempted = false;
  s->scorer.reset();
}

void NeuralJobCenter::SetScorerFactoryForTests(ScorerFactory factory) {
  State* s = state_.get();
  std::lock_guard<std::mutex> lock(s->mu);
  std::lock_guard<std::mutex> slock(s->scorer_mu);
  if (s->stopping) return;
  s->fake_factory = std::move(factory);
  s->fake_scorer.reset();
}

bool NeuralJobCenter::configured() const {
  std::lock_guard<std::mutex> lock(state_->mu);
  return state_->fake_factory != nullptr || state_->has_model_config;
}

uint64_t NeuralJobCenter::Submit(uint64_t session_key, uint64_t client_token,
                                const NeuralPool& pool,
                                const std::string& context_text) {
  State* s = state_.get();
  std::lock_guard<std::mutex> lock(s->mu);
  if (s->stopping) return 0;
  for (auto& kv : s->jobs) {
    if (kv.second->session_key == session_key && !kv.second->done)
      kv.second->superseded = true;
  }
  const uint64_t id = ++s->next_id;
  auto job = std::make_shared<JobRecord>();
  job->job_id = id;
  job->session_key = session_key;
  job->client_token = client_token;
  job->pool = pool;
  job->pool.observed.clear();  // scoring never sees raw scanned summary or target
  job->context_text = context_text;
  job->enqueued_at = Clock::now();
  s->jobs[id] = job;
  while (s->jobs.size() > 128) {
    auto first = s->jobs.begin();
    if (!first->second->done && first->first != id) break;
    s->jobs.erase(first);
  }
  s->queue.push_back(job);
  s->cv.notify_one();
  return id;
}

bool NeuralJobCenter::Poll(uint64_t job_id, NeuralJobResult* out) const {
  return PollForSession(job_id, 0, 0, out);
}

bool NeuralJobCenter::PollForSession(uint64_t job_id, uint64_t session_key,
                                     uint64_t expected_version,
                                     NeuralJobResult* out) const {
  if (!out) return false;
  std::lock_guard<std::mutex> lock(state_->mu);
  const auto it = state_->jobs.find(job_id);
  if (it == state_->jobs.end()) {
    *out = NeuralJobResult{};
    out->status = NeuralRerankStatus::kStale;
    out->job_id = job_id;
    out->detail = "unknown-job";
    return false;
  }
  if (session_key != 0 && it->second->session_key != session_key) {
    const uint64_t sv = it->second->pool.version;
    *out = NeuralJobResult{};
    out->status = NeuralRerankStatus::kStale;
    out->job_id = job_id;
    out->source_version = sv;
    out->detail = "session-mismatch";
    return true;
  }
  if (it->second->superseded) {
    *out = NeuralJobResult{};
    out->job_id = job_id;
    out->source_version = it->second->pool.version;
    out->status = NeuralRerankStatus::kStale;
    out->detail = "superseded";
    return true;
  }
  if (!it->second->done) {
    *out = NeuralJobResult{};
    out->job_id = job_id;
    out->source_version = it->second->pool.version;
    out->status = NeuralRerankStatus::kPending;
    out->detail = "pending";
    return true;
  }
  *out = it->second->result;
  out->source_version = it->second->pool.version;
  if (expected_version != 0 &&
      (out->status == NeuralRerankStatus::kReady ||
       out->status == NeuralRerankStatus::kSuggestionOnly) &&
      out->source_version != expected_version) {
    out->status = NeuralRerankStatus::kStale;
    out->detail = "version-mismatch";
    out->view.clear();
    out->has_suggestion = false;
    return true;
  }
  return true;
}

}  // namespace autoime
