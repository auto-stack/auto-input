// PLAN-025 local ONNX Runtime dynamic scorer for Metasequoia keystroke LM (.ort).
// ORT is loaded at runtime (never statically linked into the IME); missing or
// corrupt runtime/model files never break normal pinyin input.
#ifndef AUTOIME_CORE_NEURAL_ORT_H_
#define AUTOIME_CORE_NEURAL_ORT_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "neural_rank.h"

namespace autoime {

class NeuralScorer {
 public:
  virtual ~NeuralScorer() = default;
  // Scores candidate texts conditioned on committed context. On failure returns
  // false and never supplies partial scores; *status_code is a fixed reason code.
  virtual bool Score(const std::vector<std::string>& texts_utf8,
                     const std::string& context_utf8,
                     uint32_t timeout_ms, double* elapsed_ms_out,
                     std::vector<double>* scores_out,
                     std::string* status_code) = 0;
};

class OnnxNeuralScorer : public NeuralScorer {
 public:
  // ort_lib_path: absolute path to onnxruntime.dll / libonnxruntime.so.1.
  OnnxNeuralScorer(const NeuralModelSpec& spec, const std::string& ort_lib_path);
  ~OnnxNeuralScorer() override;
  OnnxNeuralScorer(const OnnxNeuralScorer&) = delete;
  OnnxNeuralScorer& operator=(const OnnxNeuralScorer&) = delete;

  bool Initialize(std::string* status_code);
  bool loaded() const;

  bool Score(const std::vector<std::string>& texts_utf8,
             const std::string& context_utf8,
             uint32_t timeout_ms, double* elapsed_ms_out,
             std::vector<double>* scores_out,
             std::string* status_code) override;

 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
};

}  // namespace autoime

#endif  // AUTOIME_CORE_NEURAL_ORT_H_
