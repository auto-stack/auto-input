#include "neural_rank.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace autoime {
namespace {

uint32_t Ror(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

struct Sha256Ctx {
  uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
  uint64_t total_bytes = 0;
  uint8_t block[64]{};
  size_t used = 0;

  void Compress(const uint8_t* p) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = (static_cast<uint32_t>(p[i * 4]) << 24) |
             (static_cast<uint32_t>(p[i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(p[i * 4 + 2]) << 8) |
             static_cast<uint32_t>(p[i * 4 + 3]);
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = Ror(w[i - 15], 7) ^ Ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = Ror(w[i - 2], 17) ^ Ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t s1 = Ror(e, 6) ^ Ror(e, 11) ^ Ror(e, 25);
      const uint32_t ch = (e & f) ^ (~e & g);
      const uint32_t t1 = hh + s1 + ch + k[i] + w[i];
      const uint32_t s0 = Ror(a, 2) ^ Ror(a, 13) ^ Ror(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = s0 + maj;
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }

  void Update(const uint8_t* data, size_t n) {
    total_bytes += n;
    while (n > 0) {
      const size_t take = (std::min)(n, sizeof(block) - used);
      std::memcpy(block + used, data, take);
      used += take;
      data += take;
      n -= take;
      if (used == sizeof(block)) {
        Compress(block);
        used = 0;
      }
    }
  }

  void Final(uint8_t out[32]) {
    const uint64_t bits = total_bytes * 8;
    uint8_t pad[128]{};
    pad[0] = 0x80;
    const size_t pad_len = used < 56 ? 56 - used : 120 - used;
    Update(pad, pad_len);
    uint8_t len_be[8];
    for (int i = 0; i < 8; ++i) len_be[i] = static_cast<uint8_t>((bits >> (56 - i * 8)) & 0xff);
    Update(len_be, 8);
    for (int i = 0; i < 8; ++i) {
      out[i * 4] = static_cast<uint8_t>(h[i] >> 24);
      out[i * 4 + 1] = static_cast<uint8_t>(h[i] >> 16);
      out[i * 4 + 2] = static_cast<uint8_t>(h[i] >> 8);
      out[i * 4 + 3] = static_cast<uint8_t>(h[i]);
    }
  }
};

std::string UpperHex(const uint8_t* data, size_t n) {
  static const char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) {
    out.push_back(hex[data[i] >> 4]);
    out.push_back(hex[data[i] & 0xf]);
  }
  return out;
}

size_t SkipWs(const std::string& s, size_t pos) {
  while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
  return pos;
}

bool ParseJsonStringAt(const std::string& s, size_t* pos, std::string* out) {
  size_t i = SkipWs(s, *pos);
  if (i >= s.size() || s[i] != '"') return false;
  ++i;
  out->clear();
  while (i < s.size()) {
    const char c = s[i++];
    if (c == '"') {
      *pos = i;
      return true;
    }
    if (c == '\\') {
      if (i >= s.size()) return false;
      const char esc = s[i++];
      switch (esc) {
        case '"': out->push_back('"'); break;
        case '\\': out->push_back('\\'); break;
        case '/': out->push_back('/'); break;
        case 'n': out->push_back('\n'); break;
        case 'r': out->push_back('\r'); break;
        case 't': out->push_back('\t'); break;
        case 'b': out->push_back('\b'); break;
        case 'f': out->push_back('\f'); break;
        case 'u': {
          if (i + 4 > s.size()) return false;
          unsigned cp = 0;
          for (int k = 0; k < 4; ++k) {
            const char hc = s[i++];
            cp <<= 4;
            if (hc >= '0' && hc <= '9') cp |= static_cast<unsigned>(hc - '0');
            else if (hc >= 'a' && hc <= 'f') cp |= static_cast<unsigned>(hc - 'a' + 10);
            else if (hc >= 'A' && hc <= 'F') cp |= static_cast<unsigned>(hc - 'A' + 10);
            else return false;
          }
          if (cp < 0x80) {
            out->push_back(static_cast<char>(cp));
          } else if (cp < 0x800) {
            out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
          } else {
            out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
          }
          break;
        }
        default: return false;
      }
    } else {
      if (static_cast<unsigned char>(c) < 0x20) return false;
      out->push_back(c);
    }
  }
  return false;
}

bool ExtractJsonString(const std::string& json, const std::string& key, std::string* value) {
  const std::string needle = "\"" + key + "\"";
  size_t p = json.find(needle);
  if (p == std::string::npos) return false;
  p = SkipWs(json, p + needle.size());
  if (p >= json.size() || json[p] != ':') return false;
  p = SkipWs(json, p + 1);
  return ParseJsonStringAt(json, &p, value);
}

bool StartsWith(const std::string& s, const std::string& prefix) {
  return s.compare(0, prefix.size(), prefix) == 0;
}

bool IsTrustedLeader(const PoolCandidate& c) {
  if (!c.covers_input) return true;
  return !c.movable;
}

uint32_t CountSpacesSyllables(const std::string& reading) {
  if (reading.empty()) return 0;
  uint32_t n = 1;
  for (char c : reading) {
    if (c == ' ') ++n;
  }
  return n;
}

std::string DirName(const std::string& path) {
  const size_t pos = path.find_last_of("/\\");
  return pos == std::string::npos ? std::string() : path.substr(0, pos);
}

std::string BaseNameNoExt(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
  const size_t dot = base.find_last_of('.');
  return dot == std::string::npos ? base : base.substr(0, dot);
}

std::string JoinPath(const std::string& dir, const std::string& name) {
  if (dir.empty()) return name;
  return dir + "/" + name;
}

bool FileExistsReadable(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return f.good();
}

bool VerifyFileHash(const std::string& path, uint32_t expected_bytes,
                    const std::string& expected_sha, uintmax_t* bytes_out) {
  uintmax_t bytes = 0;
  std::string sha;
  if (!Sha256FileHex(path, &bytes, &sha, nullptr)) return false;
  if (bytes_out) *bytes_out = bytes;
  return bytes == expected_bytes && sha == expected_sha;
}

bool ExtractJsonObjectSlice(const std::string& src, const std::string& key,
                           std::string* out) {
  const std::string needle = "\"" + key + "\"";
  size_t search = 0;
  while (true) {
    const size_t kp = src.find(needle, search);
    if (kp == std::string::npos) return false;
    size_t p = kp + needle.size();
    while (p < src.size() && (src[p] == ' ' || src[p] == '\t' || src[p] == '\r' || src[p] == '\n')) ++p;
    if (p >= src.size() || src[p] != ':') {
      search = kp + needle.size();
      continue;
    }
    ++p;
    while (p < src.size() && (src[p] == ' ' || src[p] == '\t' || src[p] == '\r' || src[p] == '\n')) ++p;
    if (p >= src.size() || src[p] != '{') {
      search = kp + needle.size();
      continue;
    }
    const size_t start = p;
    size_t depth = 0;
    bool in_str = false, esc = false;
    for (; p < src.size(); ++p) {
      const char ch = src[p];
      if (in_str) {
        if (esc) esc = false;
        else if (ch == '\\') esc = true;
        else if (ch == '"') in_str = false;
        continue;
      }
      if (ch == '"') { in_str = true; continue; }
      if (ch == '{') ++depth;
      else if (ch == '}') {
        if (depth == 0) return false;
        --depth;
        if (depth == 0) {
          *out = src.substr(start, p - start + 1);
          return true;
        }
      }
    }
    return false;
  }
}

}  // namespace

std::vector<std::string> NeuralUtf8Chars(const std::string& utf8) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < utf8.size()) {
    const unsigned char c = static_cast<unsigned char>(utf8[i]);
    size_t len = 1;
    if ((c & 0x80) == 0) len = 1;
    else if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > utf8.size()) len = 1;
    out.push_back(utf8.substr(i, len));
    i += len;
  }
  return out;
}

size_t NeuralUtf8CharCount(const std::string& utf8) { return NeuralUtf8Chars(utf8).size(); }

bool Sha256FileHex(const std::string& path, uintmax_t* bytes_out,
                   std::string* sha256_upper, std::string* error) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    if (error) *error = "open-failed";
    return false;
  }
  Sha256Ctx ctx;
  std::vector<char> buf(1u << 20);
  uintmax_t total = 0;
  while (f) {
    f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize got = f.gcount();
    if (got > 0) {
      ctx.Update(reinterpret_cast<const uint8_t*>(buf.data()), static_cast<size_t>(got));
      total += static_cast<uintmax_t>(got);
    }
  }
  if (f.bad()) {
    if (error) *error = "read-error";
    return false;
  }
  uint8_t digest[32];
  ctx.Final(digest);
  if (bytes_out) *bytes_out = total;
  if (sha256_upper) *sha256_upper = UpperHex(digest, 32);
  return true;
}

bool ReadSmallFile(const std::string& path, std::string* out, size_t max_bytes) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return false;
  const std::streampos end = f.tellg();
  if (end < 0 || static_cast<size_t>(end) > max_bytes) return false;
  f.seekg(0, std::ios::beg);
  out->resize(static_cast<size_t>(end));
  if (!out->empty() && !f.read(out->data(), end)) return false;
  return true;
}

void ClassifyPoolCandidate(PoolCandidate* item, const std::string& input_raw,
                           bool session_local_clean) {
  if (!item) return;
  const size_t input_len = input_raw.size();
  item->covers_input = input_len > 0 && item->end_pos == static_cast<int32_t>(input_len);
  item->movable = false;
  if (!session_local_clean) {
    item->protect_reason = "local_state";
    return;
  }
  if (StartsWith(item->genuine_type, "autoime_personal/") ||
      item->outer_type.find("autoime_personal") != std::string::npos) {
    item->protect_reason = "personal";
    return;
  }
  if (StartsWith(item->genuine_type, "autoime_terms/")) {
    item->protect_reason = "terms";
    return;
  }
  if (item->learned_count >= 0) {
    item->protect_reason = "learned_personal";
    return;
  }
  if ((item->genuine_type != "sentence" && item->genuine_type != "phrase" &&
       item->genuine_type != "user_phrase") ||
      item->reading.empty()) {
    item->protect_reason = "source_table_or_unknown";
    return;
  }
  if (!item->covers_input) {
    item->protect_reason = "partial_coverage";
    return;
  }
  const size_t chars = NeuralUtf8CharCount(item->text);
  if (chars < 2) {
    item->protect_reason = "single_char";
    return;
  }
  for (unsigned char c : item->text) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
      item->protect_reason = "ascii_identifier";
      return;
    }
  }
  if (CountSpacesSyllables(item->reading) != chars) {
    item->protect_reason = "syllable_mismatch";
    return;
  }
  std::string input_letters, reading_letters;
  for (unsigned char c : input_raw)
    if (c != 39 && c != 32) input_letters.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c));
  for (unsigned char c : item->reading)
    if (c != ' ') reading_letters.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c));
  if (input_letters != reading_letters) {
    item->protect_reason = "non_exact_code";
    return;
  }
  item->protect_reason.clear();
  item->movable = true;
}

bool ParseLuaPoolSlice(const std::string& reply, std::vector<PoolCandidate>* out) {
  if (!out) return false;
  out->clear();
  if (reply.empty()) return true;
  size_t pos = 0;
  while (pos < reply.size()) {
    const size_t nl = reply.find('\n', pos);
    const size_t end = nl == std::string::npos ? reply.size() : nl;
    const std::string line = reply.substr(pos, end - pos);
    pos = nl == std::string::npos ? reply.size() : nl + 1;
    if (line.empty()) continue;
    std::vector<std::string> fields;
    size_t fp = 0;
    for (int k = 0; k < 9; ++k) {
      const size_t tab = line.find('\t', fp);
      if (tab == std::string::npos) return false;
      fields.push_back(line.substr(fp, tab - fp));
      fp = tab + 1;
    }
    fields.push_back(line.substr(fp));
    auto parse_i32 = [](const std::string& s, int32_t* v) -> bool {
      if (s.empty()) return false;
      char* e = nullptr;
      const long val = std::strtol(s.c_str(), &e, 10);
      if (e != s.c_str() + s.size()) return false;
      *v = static_cast<int32_t>(val);
      return true;
    };
    PoolCandidate c;
    if (!parse_i32(fields[0], &c.abs_index) ||
        !parse_i32(fields[1], &c.end_pos) ||
        !parse_i32(fields[2], &c.start_pos) ||
        !parse_i32(fields[5], &c.learned_count))
      return false;
    c.genuine_type = fields[3];
    c.outer_type = fields[4];
    c.reading = fields[6];
    c.genuine_text = fields[7];
    c.text = fields[8];
    c.comment = fields[9];
    out->push_back(std::move(c));
  }
  return true;
}

void RefreshNeuralPoolClassification(NeuralPool* pool, const std::string& input_raw,
                                     bool session_local_clean) {
  if (!pool) return;
  uint32_t movable = 0;
  for (auto& item : pool->pool) {
    ClassifyPoolCandidate(&item, input_raw, session_local_clean);
    if (item.movable) ++movable;
  }
  if (pool->has_leader) ClassifyPoolCandidate(&pool->leader, input_raw, session_local_clean);
  pool->movable_count = movable;
  pool->leader_trusted = pool->has_leader ? IsTrustedLeader(pool->leader) : true;
}

std::vector<size_t> RerankedPoolOrder(const NeuralPool& pool,
                                      const std::vector<double>& scores,
                                      double margin) {
  std::vector<size_t> order(pool.pool.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  if (!pool.rerankable() || scores.size() < pool.pool.size()) return order;
  std::vector<size_t> positions, movable_indices;
  for (size_t i = 0; i < pool.pool.size(); ++i) {
    if (pool.pool[i].movable) {
      positions.push_back(i);
      movable_indices.push_back(i);
    }
  }
  if (movable_indices.size() < 2) return order;
  std::stable_sort(movable_indices.begin(), movable_indices.end(),
                   [&](size_t a, size_t b) {
                     if (scores[a] > scores[b] + margin) return true;
                     if (scores[b] > scores[a] + margin) return false;
                     return a < b;
                   });
  std::vector<size_t> result = order;
  for (size_t k = 0; k < positions.size(); ++k) {
    result[positions[k]] = movable_indices[k];
  }
  return result;
}

TargetPoolMetrics ComputeTargetPoolMetrics(const NeuralPool& pool,
                                           const std::string& target) {
  TargetPoolMetrics m;
  if (target.empty() || pool.status != NeuralPoolStatus::kOk) return m;
  int cover_rank = 0;
  for (size_t i = 0; i < pool.observed.size(); ++i) {
    const auto& obs = pool.observed[i];
    if (obs.text == target && m.text_rank == 0) m.text_rank = static_cast<int>(i + 1);
    if (obs.covers_input) {
      ++cover_rank;
      if (obs.text == target && m.rank == 0) m.rank = cover_rank;
    }
  }
  for (size_t i = 0; i < pool.pool.size(); ++i) {
    if (pool.pool[i].text == target) {
      m.pool_index = static_cast<int>(i);
      m.movable_target = pool.pool[i].movable;
      break;
    }
  }
  if (m.pool_index >= 0) {
    if (pool.movable_count < 2) m.group = "protected_single";
    else if (m.movable_target) m.group = "movable_in_pool";
    else m.group = "protected_or_cannot_move";
  } else if (pool.termination == "exhausted") {
    m.group = "absent_exhausted";
  } else {
    m.group = "not_scanned_limit";
  }
  return m;
}

void NeuralContextStore::Append(uint64_t session, const std::string& text_utf8) {
  if (text_utf8.empty()) return;
  const size_t max_store_bytes = kNeuralContextStoreChars * 4;
  std::string tail_in = text_utf8;
  if (tail_in.size() > max_store_bytes) {
    size_t start = tail_in.size() - max_store_bytes;
    while (start < tail_in.size() &&
           (static_cast<unsigned char>(tail_in[start]) & 0xC0) == 0x80)
      ++start;
    tail_in.erase(0, start);
  }
  std::lock_guard<std::mutex> lock(mu_);
  std::string& cur = text_[session];
  cur += tail_in;
  std::vector<size_t> starts;
  starts.reserve(256);
  for (size_t i = 0; i < cur.size(); ++i) {
    if ((static_cast<unsigned char>(cur[i]) & 0xC0) != 0x80) starts.push_back(i);
  }
  if (starts.size() > kNeuralContextStoreChars) {
    cur.erase(0, starts[starts.size() - kNeuralContextStoreChars]);
  }
  ++epoch_[session];
}

void NeuralContextStore::Clear(uint64_t session) {
  std::lock_guard<std::mutex> lock(mu_);
  text_.erase(session);
  ++epoch_[session];
}

void NeuralContextStore::ClearAll() {
  std::lock_guard<std::mutex> lock(mu_);
  text_.clear();
  for (auto& kv : epoch_) ++kv.second;
}

std::string NeuralContextStore::Get(uint64_t session) const {
  std::lock_guard<std::mutex> lock(mu_);
  const auto it = text_.find(session);
  return it == text_.end() ? std::string() : it->second;
}

uint64_t NeuralContextStore::Epoch(uint64_t session) const {
  std::lock_guard<std::mutex> lock(mu_);
  const auto it = epoch_.find(session);
  return it == epoch_.end() ? 0 : it->second;
}

void NeuralViewModel::BeginRequest(uint64_t request_id, uint64_t source_version,
                                   uint64_t generation, uint64_t input_epoch,
                                   uint64_t context_epoch, int32_t page_no,
                                   int32_t highlighted_view) {
  pending_ = true;
  request_id_ = request_id;
  source_version_ = source_version;
  generation_ = generation;
  input_epoch_ = input_epoch;
  context_epoch_ = context_epoch;
  page_no_ = page_no;
  highlight_view_ = highlighted_view;
}

ViewApplyResult NeuralViewModel::Complete(
    uint64_t request_id, uint64_t source_version, uint64_t context_epoch,
    uint64_t current_version, uint64_t current_generation,
    uint64_t current_input_epoch, int32_t current_page_no,
    int32_t current_highlight_view,
    const std::vector<NeuralViewItem>& view_items,
    const NeuralViewItem* late_suggestion, bool suggestion_is_prediction) {
  if (!pending_ || request_id != request_id_ || source_version != source_version_ ||
      current_version != source_version_ || current_generation != generation_ ||
      context_epoch != context_epoch_) {
    return ViewApplyResult::kDiscardStale;
  }
  (void)late_suggestion;
  (void)suggestion_is_prediction;
  pending_ = false;
  const bool interacted =
      current_input_epoch != input_epoch_ || current_page_no != page_no_ ||
      current_highlight_view != highlight_view_;
  if (interacted || view_items.empty()) return ViewApplyResult::kDiscardStale;
  items_ = view_items;
  active_ = true;
  return ViewApplyResult::kAppliedView;
}

const NeuralViewItem* NeuralViewModel::MapSlot(size_t view_slot,
                                               uint64_t current_version,
                                               uint64_t current_generation) const {
  if (!active_ || current_version != source_version_ ||
      current_generation != generation_ || view_slot >= items_.size()) {
    return nullptr;
  }
  return &items_[view_slot];
}

void NeuralViewModel::SetSuggestionSlot(const NeuralViewItem& item,
                                        uint64_t current_version) {
  if (!item.id.version || item.id.version != current_version) return;
  suggestion_ = item;
  has_suggestion_ = true;
}

void NeuralViewModel::ClearSuggestionSlot() {
  has_suggestion_ = false;
}

void NeuralViewModel::Invalidate() {
  active_ = false;
  pending_ = false;
  ++request_id_;  // any late completion carrying the old request id is dropped
  items_.clear();
  has_suggestion_ = false;
}

bool IsPlainPinyinInput(const std::string& raw_input) {
  bool letter = false;
  for (unsigned char c : raw_input) {
    if (c >= 'a' && c <= 'z') letter = true;
    else if (c != '\'') return false;
  }
  return letter;
}

bool IsCleanPredictionText(const std::string& text_utf8, size_t min_chars) {
  if (text_utf8.empty()) return false;
  const auto chars = NeuralUtf8Chars(text_utf8);
  if (chars.size() < min_chars) return false;
  for (const std::string& ch : chars) {
    unsigned char b0 = static_cast<unsigned char>(ch[0]);
    if (b0 < 0x80) return false;  // reject ASCII letters, digits, spaces, punctuation
    if (ch.size() != 3) return false;  // CJK Unified Ideographs are 3-byte UTF-8
    // U+4E00..U+9FFF (basic CJK) plus Extension A U+3400..U+4DBF allowed.
    const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0F) << 12) |
                        (static_cast<uint32_t>(static_cast<unsigned char>(ch[1]) & 0x3F) << 6) |
                        static_cast<uint32_t>(static_cast<unsigned char>(ch[2]) & 0x3F);
    if (!((cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF))) return false;
  }
  return true;
}

bool IsPredictionDuplicate(const std::string& text_utf8,
                           const std::string& genuine_text,
                           const NeuralPool& pool) {
  for (const auto& item : pool.pool) {
    if (item.text == text_utf8 || item.text == genuine_text ||
        (!genuine_text.empty() && item.genuine_text == genuine_text))
      return true;
  }
  return false;
}

bool PredictionEligible(bool capability_neural_rank, bool enabled_setting,
                        bool segment_or_sensitive, uint32_t pause_ms,
                        const std::string& committed_context_utf8,
                        const std::string& raw_input_pinyin,
                        bool pinyin_exact_match, bool version_current) {
  if (!capability_neural_rank || !enabled_setting) return false;
  if (segment_or_sensitive || !version_current || !pinyin_exact_match) return false;
  if (pause_ms < kNeuralPauseThresholdMs) return false;
  if (!IsPlainPinyinInput(raw_input_pinyin)) return false;
  const std::string compact = [&] {
    std::string s;
    for (char c : raw_input_pinyin) if (c != '\'') s.push_back(c);
    return s;
  }();
  if (committed_context_utf8.empty() && compact.size() < 12) return false;
  return true;
}

bool ParseJsonTokensArray(const std::string& json, std::vector<std::string>* tokens) {
  const size_t key = json.find("\"tokens\"");
  if (key == std::string::npos) return false;
  size_t p = SkipWs(json, key + 8);
  if (p >= json.size() || json[p] != ':') return false;
  p = SkipWs(json, p + 1);
  if (p >= json.size() || json[p] != '[') return false;
  ++p;
  tokens->clear();
  while (true) {
    p = SkipWs(json, p);
    if (p >= json.size()) return false;
    if (json[p] == ']') return true;
    std::string item;
    if (!ParseJsonStringAt(json, &p, &item)) return false;
    tokens->push_back(std::move(item));
    p = SkipWs(json, p);
    if (p < json.size() && json[p] == ',') {
      ++p;
      continue;
    }
    if (p < json.size() && json[p] == ']') return true;
    return false;
  }
}

bool ExtractJsonInt(const std::string& json, const std::string& key, int64_t* value) {
  const std::string needle = "\"" + key + "\"";
  size_t p = json.find(needle);
  if (p == std::string::npos) return false;
  p = SkipWs(json, p + needle.size());
  if (p >= json.size() || json[p] != ':') return false;
  p = SkipWs(json, p + 1);
  if (p >= json.size() || (!std::isdigit(static_cast<unsigned char>(json[p])) && json[p] != '-'))
    return false;
  char* end = nullptr;
  const long long v = std::strtoll(json.c_str() + p, &end, 10);
  if (end == json.c_str() + p) return false;
  *value = static_cast<int64_t>(v);
  return true;
}

NeuralModelInspect InspectNeuralModel(const std::string& manifest_json_path,
                                      const std::string& model_path,
                                      NeuralModelSpec* out,
                                      std::string* detail) {
  auto fail = [&](NeuralModelInspect code, const std::string& msg) {
    if (detail) *detail = msg;
    return code;
  };
  if (model_path.empty()) return fail(NeuralModelInspect::kDisabled, "no-model-configured");
  std::string manifest;
  if (!ReadSmallFile(manifest_json_path, &manifest, 1u << 20))
    return fail(NeuralModelInspect::kManifestMissing, "manifest-unreadable");
  uintmax_t model_bytes = 0;
  std::string model_sha, err;
  if (!Sha256FileHex(model_path, &model_bytes, &model_sha, &err))
    return fail(NeuralModelInspect::kMissing, "model-file-missing");

  std::string matched_key, entry_json;
  std::string models_obj;
  if (!ExtractJsonObjectSlice(manifest, "models", &models_obj))
    return fail(NeuralModelInspect::kManifestMissing, "manifest-models-object-missing");
  for (const char* key : {"8m", "25m"}) {
    std::string slice;
    if (!ExtractJsonObjectSlice(models_obj, key, &slice)) continue;
    std::string sha_expected;
    int64_t bytes_expected = -1;
    if (ExtractJsonString(slice, "sha256", &sha_expected) &&
        ExtractJsonInt(slice, "bytes", &bytes_expected) &&
        bytes_expected == static_cast<int64_t>(model_bytes) && sha_expected == model_sha) {
      matched_key = key;
      entry_json = slice;
      break;
    }
  }
  if (matched_key.empty())
    return fail(NeuralModelInspect::kCorrupt, "model-sha256-or-size-mismatch");

  const std::string dir = DirName(model_path);
  const std::string stem = BaseNameNoExt(model_path);
  auto locate_companion = [&](const std::string& expected_name, const std::string& default_name) {
    std::string cand1 = JoinPath(dir, expected_name);
    std::string cand2 = JoinPath(dir, default_name);
    std::string cand3 = JoinPath(dir, stem + ".vocab.json");
    if (FileExistsReadable(cand1)) return cand1;
    if (FileExistsReadable(cand2)) return cand2;
    if (FileExistsReadable(cand3)) return cand3;
    return std::string();
  };
  std::string vocab_expected_name, meta_expected_name;
  ExtractJsonString(entry_json, "vocab_file", &vocab_expected_name);
  ExtractJsonString(entry_json, "meta_file", &meta_expected_name);
  const std::string vocab_path = locate_companion(vocab_expected_name, stem + ".vocab.json");
  std::string meta_path = JoinPath(dir, meta_expected_name);
  if (!FileExistsReadable(meta_path)) {
    meta_path = JoinPath(dir, "model.json");
    if (!FileExistsReadable(meta_path)) meta_path = JoinPath(dir, stem + ".model.json");
  }
  if (vocab_path.empty() || !FileExistsReadable(meta_path))
    return fail(NeuralModelInspect::kMissing, "companion-file-missing");

  uintmax_t vb = 0, mb = 0;
  std::string vs, ms;
  Sha256FileHex(vocab_path, &vb, &vs, nullptr);
  Sha256FileHex(meta_path, &mb, &ms, nullptr);
  std::string vexp, mexp;
  int64_t vbytes = -1, mbytes = -1;
  ExtractJsonString(entry_json, "vocab_sha256", &vexp);
  ExtractJsonString(entry_json, "meta_sha256", &mexp);
  ExtractJsonInt(entry_json, "vocab_bytes", &vbytes);
  ExtractJsonInt(entry_json, "meta_bytes", &mbytes);
  if (vexp != vs || mexp != ms || vbytes != static_cast<int64_t>(vb) || mbytes != static_cast<int64_t>(mb))
    return fail(NeuralModelInspect::kCorrupt, "companion-sha256-mismatch");

  std::string meta_json;
  if (!ReadSmallFile(meta_path, &meta_json, 1u << 20))
    return fail(NeuralModelInspect::kCorrupt, "meta-unreadable");
  NeuralModelSpec spec;
  spec.model_id = matched_key;
  spec.model_path = model_path;
  spec.vocab_path = vocab_path;
  spec.meta_path = meta_path;
  auto read_meta_int = [&](const char* key, uint32_t* dst) -> bool {
    int64_t tmp = 0;
    if (!ExtractJsonInt(meta_json, key, &tmp) || tmp <= 0) return false;
    *dst = static_cast<uint32_t>(tmp);
    return true;
  };
  if (!read_meta_int("layers", &spec.layers) || !read_meta_int("heads", &spec.heads) ||
      !read_meta_int("head_dim", &spec.head_dim) || !read_meta_int("width", &spec.width) ||
      !read_meta_int("context_chars", &spec.context_chars))
    return fail(NeuralModelInspect::kCorrupt, "meta-fields-invalid");
  int64_t bos = 0, unk = 0;
  double margin_d = 0.0;
  if (!ExtractJsonInt(meta_json, "bos", &bos) || !ExtractJsonInt(meta_json, "unk", &unk))
    return fail(NeuralModelInspect::kCorrupt, "meta-bos-unk-missing");
  spec.bos = bos;
  spec.unk = unk;
  const std::string margin_key = "\"margin_nats_per_char\"";
  const size_t mp = manifest.find(margin_key);
  if (mp != std::string::npos) {
    const size_t colon = manifest.find(':', mp + margin_key.size());
    if (colon != std::string::npos) margin_d = std::strtod(manifest.c_str() + colon + 1, nullptr);
  }
  spec.margin = margin_d;
  if (out) *out = spec;
  return fail(NeuralModelInspect::kReady, "verified");
}

}  // namespace autoime
