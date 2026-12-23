#include "neural_ort.h"

#include <chrono>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "ort/onnxruntime_c_api.h"

namespace autoime {
namespace {

using Clock = std::chrono::steady_clock;

struct TensorBuffer {
  std::vector<float> floats;
  std::vector<int64_t> ints;
  std::vector<uint8_t> bytes;
  std::vector<int64_t> shape;
};

struct RunKeepAlive {
  std::vector<OrtValue*> inputs;
  std::vector<OrtValue*> outputs;
};

}  // namespace

struct OnnxNeuralScorer::Impl {
  NeuralModelSpec spec;
  std::string ort_lib_path;
  void* lib_handle = nullptr;
  const OrtApi* api = nullptr;
  OrtEnv* env = nullptr;
  OrtSessionOptions* session_options = nullptr;
  OrtSession* session = nullptr;
  OrtMemoryInfo* mem_info = nullptr;
  std::map<std::string, int64_t> vocab;
  bool initialized = false;
  std::string last_status = "not-initialized";
  std::mutex run_mu;

  ~Impl() {
    // Intentionally do not dlclose/FreeLibrary ORT or release OrtEnv: ORT may
    // keep internal static threads whose lifetime is tied to the module. Only
    // release per-session objects when session was created.
    if (api) {
      if (session) api->ReleaseSession(session);
      if (session_options) api->ReleaseSessionOptions(session_options);
      if (mem_info) api->ReleaseMemoryInfo(mem_info);
    }
  }

};

namespace {

bool CheckApi(OrtStatus* st, const OrtApi* api, std::string* code, const char* label) {
  if (!st) return true;
  if (code) *code = label;
  api->ReleaseStatus(st);
  return false;
}

OrtValue* NewFloatTensor(const OrtApi* api, OrtMemoryInfo* mem,
                         std::vector<float>* data, const std::vector<int64_t>& shape,
                         std::vector<OrtValue*>* keep) {
  OrtValue* v = nullptr;
  static float dummy = 0.0f;
  void* ptr = data->empty() ? static_cast<void*>(&dummy) : static_cast<void*>(data->data());
  if (!CheckApi(api->CreateTensorWithDataAsOrtValue(
                    mem, ptr, data->size() * sizeof(float), shape.data(), shape.size(),
                    ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &v),
                api, nullptr, "")) {
    return nullptr;
  }
  keep->push_back(v);
  return v;
}

OrtValue* NewInt64Tensor(const OrtApi* api, OrtMemoryInfo* mem,
                         std::vector<int64_t>* data, const std::vector<int64_t>& shape,
                         std::vector<OrtValue*>* keep) {
  OrtValue* v = nullptr;
  int64_t dummy = 0;
  void* ptr = data->empty() ? static_cast<void*>(&dummy) : static_cast<void*>(data->data());
  if (!CheckApi(api->CreateTensorWithDataAsOrtValue(
                    mem, ptr, data->size() * sizeof(int64_t), shape.data(), shape.size(),
                    ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64, &v),
                api, nullptr, "")) {
    return nullptr;
  }
  keep->push_back(v);
  return v;
}

OrtValue* NewBoolTensor(const OrtApi* api, OrtMemoryInfo* mem,
                        std::vector<uint8_t>* data, const std::vector<int64_t>& shape,
                        std::vector<OrtValue*>* keep) {
  OrtValue* v = nullptr;
  uint8_t dummy = 0;
  void* ptr = data->empty() ? static_cast<void*>(&dummy) : static_cast<void*>(data->data());
  if (!CheckApi(api->CreateTensorWithDataAsOrtValue(
                    mem, ptr, data->size(), shape.data(), shape.size(),
                    ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL, &v),
                api, nullptr, "")) {
    return nullptr;
  }
  keep->push_back(v);
  return v;
}

}  // namespace

OnnxNeuralScorer::OnnxNeuralScorer(const NeuralModelSpec& spec,
                                   const std::string& ort_lib_path)
    : impl_(std::make_shared<Impl>()) {
  impl_->spec = spec;
  impl_->ort_lib_path = ort_lib_path;
}

OnnxNeuralScorer::~OnnxNeuralScorer() = default;

bool OnnxNeuralScorer::Initialize(std::string* status_code) {
  Impl& im = *impl_;
  std::unique_lock<std::mutex> lock(im.run_mu);
  if (im.initialized) {
    if (status_code) *status_code = "ok";
    return true;
  }
  auto fail = [&](const char* code) {
    im.last_status = code;
    if (status_code) *status_code = code;
    return false;
  };
  if (im.ort_lib_path.empty()) return fail("ort-lib-missing");
  using GetBaseFn = const OrtApiBase* (ORT_API_CALL*)();
  GetBaseFn get_base = nullptr;
#ifdef _WIN32
  const std::wstring wpath = [&] {
    const int n = MultiByteToWideChar(CP_UTF8, 0, im.ort_lib_path.data(),
                                      static_cast<int>(im.ort_lib_path.size()), nullptr, 0);
    std::wstring s(static_cast<size_t>(n > 0 ? n : 0), wchar_t(0));
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, im.ort_lib_path.data(),
                                   static_cast<int>(im.ort_lib_path.size()), s.data(), n);
    return s;
  }();
  HMODULE mod = LoadLibraryExW(wpath.c_str(), nullptr,
                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
  if (!mod) return fail("ort-lib-load-failed");
  im.lib_handle = mod;
  get_base = reinterpret_cast<GetBaseFn>(GetProcAddress(mod, "OrtGetApiBase"));
#else
  void* h = dlopen(im.ort_lib_path.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (!h) return fail("ort-lib-load-failed");
  im.lib_handle = h;
  get_base = reinterpret_cast<GetBaseFn>(dlsym(h, "OrtGetApiBase"));
#endif
  if (!get_base) return fail("ort-get-api-base-missing");
  const OrtApiBase* base = get_base();
  if (!base) return fail("ort-api-base-null");
  im.api = base->GetApi(ORT_API_VERSION);
  if (!im.api) return fail("ort-api-version-mismatch");

  const OrtApi* api = im.api;
  if (!CheckApi(api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "autoime_neural", &im.env),
                api, &im.last_status, "create-env-failed"))
    return fail("create-env-failed");
  if (!CheckApi(api->CreateSessionOptions(&im.session_options),
                api, &im.last_status, "create-so-failed"))
    return fail("create-so-failed");
  if (!CheckApi(api->SetIntraOpNumThreads(im.session_options, 1),
                api, &im.last_status, "set-intra-threads-failed"))
    return fail("set-intra-threads-failed");
  if (!CheckApi(api->SetInterOpNumThreads(im.session_options, 1),
                api, &im.last_status, "set-inter-threads-failed"))
    return fail("set-inter-threads-failed");
  if (!CheckApi(api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &im.mem_info),
                api, &im.last_status, "create-meminfo-failed"))
    return fail("create-meminfo-failed");

#ifdef _WIN32
  std::wstring model_os = [&] {
    const int n = MultiByteToWideChar(CP_UTF8, 0, im.spec.model_path.data(),
                                      static_cast<int>(im.spec.model_path.size()), nullptr, 0);
    std::wstring s(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, im.spec.model_path.data(),
                                   static_cast<int>(im.spec.model_path.size()), s.data(), n);
    return s;
  }();
  OrtStatus* sess_st = api->CreateSession(im.env, model_os.c_str(), im.session_options, &im.session);
#else
  OrtStatus* sess_st = api->CreateSession(im.env, im.spec.model_path.c_str(),
                                          im.session_options, &im.session);
#endif
  if (!CheckApi(sess_st, api, &im.last_status, "create-session-failed"))
    return fail("create-session-failed");

  std::string vocab_json;
  if (!ReadSmallFile(im.spec.vocab_path, &vocab_json, 2u << 20))
    return fail("vocab-read-failed");
  std::vector<std::string> tokens;
  if (!ParseJsonTokensArray(vocab_json, &tokens) || tokens.empty())
    return fail("vocab-parse-failed");
  im.vocab.clear();
  for (size_t i = 0; i < tokens.size(); ++i) {
    if (NeuralUtf8CharCount(tokens[i]) == 1)
      im.vocab[tokens[i]] = static_cast<int64_t>(i);
  }

  // Warm-up run on tiny context so first real keystroke suggestion doesn't pay
  // lazy ORT kernel initialization cost. Unlock run_mu first: Score locks it.
  im.initialized = true;
  lock.unlock();
  std::vector<std::string> warm = {"测试", "公式"};
  double warm_ms = 0;
  std::vector<double> scores;
  std::string code;
  bool ok = Score(warm, "你好", 2000, &warm_ms, &scores, &code);
  if (!ok) {
    im.initialized = false;
    return fail(code.c_str());
  }
  if (status_code) *status_code = "ok";
  return true;
}

bool OnnxNeuralScorer::loaded() const { return impl_->initialized; }

bool OnnxNeuralScorer::Score(const std::vector<std::string>& texts_utf8,
                             const std::string& context_utf8,
                             uint32_t timeout_ms, double* elapsed_ms_out,
                             std::vector<double>* scores_out,
                             std::string* status_code) {
  Impl& im = *impl_;
  std::lock_guard<std::mutex> lock(im.run_mu);
  auto fail = [&](const char* code) {
    if (status_code) *status_code = code;
    return false;
  };
  if (!im.initialized || !im.session) return fail("scorer-not-loaded");
  if (texts_utf8.empty()) return fail("empty-candidates");

  const auto t0 = Clock::now();
  const OrtApi* api = im.api;
  im.last_status.clear();

  auto encode = [&](const std::string& s) {
    std::vector<int64_t> out;
    for (const std::string& ch : NeuralUtf8Chars(s)) {
      const auto it = im.vocab.find(ch);
      out.push_back(it == im.vocab.end() ? im.spec.unk : it->second);
    }
    return out;
  };

  // Context = [BOS] + last min(context_chars, token_count) context ids using the
  // fixed spec.context_chars (64) tail window (fixed-rule variant of score_ort.py's
  // tail window; all PLAN-025 selection and A/B/C/D runs use this same rule).
  std::vector<int64_t> ctx_tokens = encode(context_utf8);
  if (ctx_tokens.size() > im.spec.context_chars)
    ctx_tokens.erase(ctx_tokens.begin(), ctx_tokens.begin() + (ctx_tokens.size() - im.spec.context_chars));
  std::vector<int64_t> ctx;
  ctx.reserve(ctx_tokens.size() + 1);
  ctx.push_back(im.spec.bos);
  ctx.insert(ctx.end(), ctx_tokens.begin(), ctx_tokens.end());
  const int64_t nc = static_cast<int64_t>(ctx.size());
  if (nc < 1) return fail("context-too-short");

  std::vector<OrtValue*> keep;
  std::vector<const char*> input_names;
  std::vector<OrtValue*> input_values;
  auto push_f = [&](const char* name, std::vector<float>& data, const std::vector<int64_t>& shape) {
    OrtValue* v = NewFloatTensor(api, im.mem_info, &data, shape, &keep);
    if (!v) return false;
    input_names.push_back(name);
    input_values.push_back(v);
    return true;
  };
  auto push_i = [&](const char* name, std::vector<int64_t>& data, const std::vector<int64_t>& shape) {
    OrtValue* v = NewInt64Tensor(api, im.mem_info, &data, shape, &keep);
    if (!v) return false;
    input_names.push_back(name);
    input_values.push_back(v);
    return true;
  };
  auto push_b = [&](const char* name, std::vector<uint8_t>& data, const std::vector<int64_t>& shape) {
    OrtValue* v = NewBoolTensor(api, im.mem_info, &data, shape, &keep);
    if (!v) return false;
    input_names.push_back(name);
    input_values.push_back(v);
    return true;
  };
  auto release_inputs = [&]() {
    for (OrtValue* v : keep) api->ReleaseValue(v);
    keep.clear();
    input_names.clear();
    input_values.clear();
  };

  // Context pass with empty cache.
  std::vector<float> empty_k, empty_v, empty_h, empty_z;
  std::vector<int64_t> empty_nodes = ctx, positions(ctx.size());
  for (size_t i = 0; i < positions.size(); ++i) positions[i] = static_cast<int64_t>(i);
  std::vector<uint8_t> vis_ctx(static_cast<size_t>(nc * nc), 0);
  for (int64_t i = 0; i < nc; ++i)
    for (int64_t j = 0; j <= i; ++j) vis_ctx[static_cast<size_t>(i * nc + j)] = 1;
  std::vector<int64_t> cand_dummy{ctx[0]}, steps_dummy{0}, len_dummy{1};
  const int64_t L = im.spec.layers, H = im.spec.heads, D = im.spec.head_dim, W = im.spec.width;
  std::vector<int64_t> kshape{L, H, 0, D}, hshape{0, W}, zshape{0};

  if (!push_f("cache_k", empty_k, kshape) || !push_f("cache_v", empty_v, kshape) ||
      !push_f("cache_h", empty_h, hshape) || !push_f("cache_z", empty_z, zshape) ||
      !push_i("nodes", empty_nodes, {nc}) || !push_i("positions", positions, {nc}) ||
      !push_b("visible", vis_ctx, {nc, nc}) ||
      !push_i("candidates", cand_dummy, {1, 1}) || !push_i("steps", steps_dummy, {1, 1}) ||
      !push_i("lengths", len_dummy, {1})) {
    release_inputs();
    return fail("tensor-create-failed");
  }
  const char* out_names[5] = {"scores", "next_k", "next_v", "next_h", "next_z"};
  OrtValue* ctx_out[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  OrtStatus* st = api->Run(im.session, nullptr, input_names.data(), input_values.data(),
                           input_names.size(), out_names, 5, ctx_out);
  release_inputs();
  if (!CheckApi(st, api, &im.last_status, "context-run-failed")) {
    for (OrtValue* o : ctx_out) if (o) api->ReleaseValue(o);
    return fail("context-run-failed");
  }

  TensorBuffer ck, cv, ch, cz;
  auto copy_float_out = [&](OrtValue* v, TensorBuffer& dst) -> bool {
    if (!v) return false;
    OrtTensorTypeAndShapeInfo* info = nullptr;
    if (!CheckApi(api->GetTensorTypeAndShape(v, &info), api, nullptr, "")) return false;
    size_t ndim = 0;
    if (api->GetDimensionsCount(info, &ndim)) { api->ReleaseTensorTypeAndShapeInfo(info); return false; }
    dst.shape.resize(ndim);
    if (api->GetDimensions(info, dst.shape.data(), ndim)) { api->ReleaseTensorTypeAndShapeInfo(info); return false; }
    size_t count = 1;
    for (int64_t d : dst.shape) count *= static_cast<size_t>(d < 0 ? 0 : d);
    api->ReleaseTensorTypeAndShapeInfo(info);
    dst.floats.resize(count);
    void* p = nullptr;
    if (!CheckApi(api->GetTensorMutableData(v, &p), api, nullptr, "")) return false;
    if (count) std::memcpy(dst.floats.data(), p, count * sizeof(float));
    return true;
  };
  bool cache_ok = copy_float_out(ctx_out[1], ck) && copy_float_out(ctx_out[2], cv) &&
                  copy_float_out(ctx_out[3], ch) && copy_float_out(ctx_out[4], cz);
  for (OrtValue* o : ctx_out) if (o) api->ReleaseValue(o);
  if (!cache_ok) return fail("cache-copy-failed");

  // Keystroke candidate pass (one-shot bodies, cached prefixes empty — matches
  // upstream score_ort.py keystroke_feed over full candidate strings).
  std::vector<std::vector<int64_t>> bodies;
  bodies.reserve(texts_utf8.size());
  size_t width = 1;
  for (const std::string& t : texts_utf8) {
    auto body = encode(t);
    if (body.size() > 128) body.resize(128);
    if (body.empty()) body.push_back(im.spec.unk);
    if (body.size() > width) width = body.size();
    bodies.push_back(std::move(body));
  }
  const int64_t b = static_cast<int64_t>(bodies.size());
  std::vector<int64_t> fresh_positions;
  std::map<std::vector<int64_t>, int64_t> index;
  std::vector<std::vector<int64_t>> fresh;
  for (const auto& body : bodies) {
    for (size_t t = 1; t < body.size(); ++t) {
      std::vector<int64_t> prefix(body.begin(), body.begin() + static_cast<ptrdiff_t>(t));
      if (index.find(prefix) == index.end()) {
        const int64_t node_pos = nc + static_cast<int64_t>(fresh.size());
        index[prefix] = node_pos;
        fresh.push_back(std::move(prefix));
      }
    }
  }
  const int64_t n_fresh = static_cast<int64_t>(fresh.size());
  std::vector<int64_t> nodes, positions2, cands(static_cast<size_t>(b * static_cast<int64_t>(width)), 0);
  std::vector<uint8_t> vis;
  std::vector<int64_t> steps(static_cast<size_t>(b * static_cast<int64_t>(width)), 0),
      lengths(b);
  nodes.reserve(fresh.size());
  positions2.reserve(fresh.size());
  for (size_t i = 0; i < fresh.size(); ++i) {
    nodes.push_back(fresh[i].back());
    positions2.push_back(nc + static_cast<int64_t>(fresh[i].size()) - 1);
  }
  vis.resize(static_cast<size_t>(n_fresh * (nc + n_fresh)), 0);
  const int64_t mn = nc + n_fresh;
  for (int64_t r = 0; r < n_fresh; ++r) {
    const auto& p = fresh[static_cast<size_t>(r)];
    const size_t row_base = static_cast<size_t>(r * mn);
    for (int64_t j = 0; j < nc; ++j) vis[row_base + static_cast<size_t>(j)] = 1;
    for (int64_t c = 0; c < n_fresh; ++c) {
      const auto& q = fresh[static_cast<size_t>(c)];
      bool ok_q = q.size() <= p.size();
      if (ok_q && !std::equal(q.begin(), q.end(), p.begin())) ok_q = false;
      vis[row_base + static_cast<size_t>(nc + c)] = ok_q ? 1 : 0;
    }
  }
  for (int64_t r = 0; r < b; ++r) {
    const auto& body = bodies[static_cast<size_t>(r)];
    lengths[static_cast<size_t>(r)] = static_cast<int64_t>(body.size());
    const size_t row = static_cast<size_t>(r * static_cast<int64_t>(width));
    for (size_t t = 0; t < body.size(); ++t) cands[row + t] = body[t];
    for (size_t t = 0; t < width; ++t) {
      int64_t s = 0;
      if (t < body.size()) {
        if (t == 0) {
          s = nc - 1;
        } else {
          std::vector<int64_t> prefix(body.begin(), body.begin() + static_cast<ptrdiff_t>(t));
          s = index[prefix];
        }
      }
      steps[row + t] = s;
    }
  }

  std::vector<float> empty_h2, empty_z2, ck_h, cv_h, ch_h, cz_h;
  std::vector<int64_t> empty_len = lengths;
  ck_h = ck.floats; cv_h = cv.floats; ch_h = ch.floats; cz_h = cz.floats;
  if (!push_f("cache_k", ck_h, ck.shape) || !push_f("cache_v", cv_h, cv.shape) ||
      !push_f("cache_h", ch_h, ch.shape) || !push_f("cache_z", cz_h, cz.shape) ||
      !push_i("nodes", nodes, {n_fresh}) || !push_i("positions", positions2, {n_fresh}) ||
      !push_b("visible", vis, {n_fresh, mn}) ||
      !push_i("candidates", cands, {b, static_cast<int64_t>(width)}) ||
      !push_i("steps", steps, {b, static_cast<int64_t>(width)}) ||
      !push_i("lengths", empty_len, {b})) {
    release_inputs();
    return fail("key-tensor-create-failed");
  }
  OrtValue* key_out[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
  st = api->Run(im.session, nullptr, input_names.data(), input_values.data(),
                input_names.size(), out_names, 5, key_out);
  release_inputs();
  if (!CheckApi(st, api, &im.last_status, "key-run-failed")) {
    for (OrtValue* o : key_out) if (o) api->ReleaseValue(o);
    return fail("key-run-failed");
  }

  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
  if (elapsed_ms_out) *elapsed_ms_out = elapsed_ms;

  std::vector<double> out_scores;
  if (key_out[0]) {
    void* p = nullptr;
    OrtStatus* gs = api->GetTensorMutableData(key_out[0], &p);
    if (!gs && p) {
      const float* f = static_cast<const float*>(p);
      for (size_t i = 0; i < texts_utf8.size(); ++i)
        out_scores.push_back(static_cast<double>(f[i]));
    } else if (gs) {
      api->ReleaseStatus(gs);
    }
  }
  for (OrtValue* o : key_out) if (o) api->ReleaseValue(o);

  if (timeout_ms == 0 || elapsed_ms > static_cast<double>(timeout_ms))
    return fail("timeout");
  if (out_scores.size() != texts_utf8.size()) return fail("score-shape-mismatch");
  if (scores_out) *scores_out = std::move(out_scores);
  if (status_code) *status_code = "ok";
  return true;
}

}  // namespace autoime
