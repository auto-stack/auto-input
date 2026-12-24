#include "lookup_contract.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <utility>

namespace autoime {

const LookupJson* LookupJson::Find(const char* key) const {
  if (type != Obj) return nullptr;
  auto it = obj.find(key);
  return it == obj.end() ? nullptr : &it->second;
}
std::string LookupJson::StrVal(const char* key) const {
  const LookupJson* v = Find(key);
  return (v && v->type == Str) ? v->str : std::string();
}

namespace {

void AppendUtf8Cp(uint32_t cp, std::string* out) {
  if (cp <= 0x7F) out->push_back(static_cast<char>(cp));
  else if (cp <= 0x7FF) {
    out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

class JParser {
 public:
  explicit JParser(const std::string& s) : s_(s) {}
  bool Parse(LookupJson* out) {
    if (s_.size() > (2u << 20)) return false;
    SkipWs();
    if (!ParseVal(out, 0)) return false;
    SkipWs();
    return pos_ == s_.size();
  }

 private:
  const std::string& s_;
  size_t pos_ = 0;

  void SkipWs() {
    while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' ||
           s_[pos_] == '\n' || s_[pos_] == '\r')) ++pos_;
  }
  bool ParseVal(LookupJson* out, int depth) {
    if (depth > 16 || pos_ >= s_.size()) return false;
    SkipWs();
    const char c = s_[pos_];
    if (c == '{') return ParseObj(out, depth + 1);
    if (c == '[') return ParseArr(out, depth + 1);
    if (c == '"') { out->type = LookupJson::Str; return ParseStr(&out->str); }
    if (c == 't' && s_.compare(pos_, 4, "true") == 0) {
      pos_ += 4; out->type = LookupJson::Bool; out->b = true; return true;
    }
    if (c == 'f' && s_.compare(pos_, 5, "false") == 0) {
      pos_ += 5; out->type = LookupJson::Bool; out->b = false; return true;
    }
    if (c == 'n' && s_.compare(pos_, 4, "null") == 0) {
      pos_ += 4; out->type = LookupJson::Null; return true;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return ParseNum(out);
    return false;
  }
  bool ParseObj(LookupJson* out, int depth) {
    out->type = LookupJson::Obj;
    ++pos_;
    SkipWs();
    if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
    while (pos_ < s_.size()) {
      SkipWs();
      if (pos_ >= s_.size() || s_[pos_] != '"') return false;
      std::string key;
      if (!ParseStr(&key)) return false;
      SkipWs();
      if (pos_ >= s_.size() || s_[pos_] != ':') return false;
      ++pos_;
      LookupJson v;
      if (!ParseVal(&v, depth)) return false;
      out->obj[key] = std::move(v);
      SkipWs();
      if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
      if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
      return false;
    }
    return false;
  }
  bool ParseArr(LookupJson* out, int depth) {
    out->type = LookupJson::Arr;
    ++pos_;
    SkipWs();
    if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
    while (pos_ < s_.size()) {
      LookupJson v;
      if (!ParseVal(&v, depth)) return false;
      out->arr.push_back(std::move(v));
      SkipWs();
      if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
      if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
      return false;
    }
    return false;
  }
  bool Hex4(uint32_t* v) {
    if (pos_ + 4 > s_.size()) return false;
    uint32_t r = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = s_[pos_++];
      r <<= 4;
      if (c >= '0' && c <= '9') r |= (c - '0');
      else if (c >= 'a' && c <= 'f') r |= (c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') r |= (c - 'A' + 10);
      else return false;
    }
    *v = r;
    return true;
  }
  bool ParseStr(std::string* out) {
    ++pos_;  // opening quote
    out->clear();
    while (pos_ < s_.size()) {
      const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c != '\\') { out->push_back(static_cast<char>(c)); continue; }
      if (pos_ >= s_.size()) return false;
      const char esc = s_[pos_++];
      switch (esc) {
        case '"': out->push_back('"'); break;
        case '\\': out->push_back('\\'); break;
        case '/': out->push_back('/'); break;
        case 'b': out->push_back('\b'); break;
        case 'f': out->push_back('\f'); break;
        case 'n': out->push_back('\n'); break;
        case 'r': out->push_back('\r'); break;
        case 't': out->push_back('\t'); break;
        case 'u': {
          uint32_t cp = 0;
          if (!Hex4(&cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (pos_ + 2 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') return false;
            pos_ += 2;
            uint32_t lo = 0;
            if (!Hex4(&lo) || lo < 0xDC00 || lo > 0xDFFF) return false;
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return false;
          }
          AppendUtf8Cp(cp, out);
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool ParseNum(LookupJson* out) {
    const size_t start = pos_;
    if (s_[pos_] == '-') ++pos_;
    if (pos_ >= s_.size() || !isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
    while (pos_ < s_.size() && isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    if (pos_ < s_.size() && s_[pos_] == '.') {
      ++pos_;
      if (pos_ >= s_.size() || !isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
      while (pos_ < s_.size() && isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
      if (pos_ >= s_.size() || !isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
      while (pos_ < s_.size() && isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    out->type = LookupJson::Num;
    out->num = std::strtod(s_.c_str() + start, nullptr);
    return true;
  }
};

// Strict UTF-8 decode: rejects truncated sequences, bad continuations,
// overlong forms, surrogates and code points above U+10FFFF.
bool DecodeUtf8(const std::string& utf8, std::vector<uint32_t>* cps) {
  cps->clear();
  size_t i = 0;
  while (i < utf8.size()) {
    const unsigned char c = static_cast<unsigned char>(utf8[i]);
    uint32_t cp = 0;
    size_t n = 0;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
    else return false;
    if (i + n > utf8.size()) return false;
    for (size_t k = 1; k < n; ++k) {
      const unsigned char cc = static_cast<unsigned char>(utf8[i + k]);
      if ((cc & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3F);
    }
    if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) ||
        cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
      return false;
    cps->push_back(cp);
    i += n;
  }
  return true;
}

std::string JsonEscape(const std::string& s) {
  static const char hex[] = "0123456789abcdef";
  std::string out;
  for (unsigned char c : s) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c < 0x20) {
      out += "\\u00";
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

}  // namespace

bool IsLookupWhitespace(uint32_t cp) {
  return (cp >= 0x09 && cp <= 0x0D) || cp == 0x20 || cp == 0x85 || cp == 0xA0 ||
         cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 ||
         cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

bool ParseLookupJson(const std::string& body, LookupJson* out) {
  return JParser(body).Parse(out);
}

LookupStatus ValidateLookupRequest(const LookupRequest& req,
                                   const std::vector<std::string>& allowed_sources) {
  if (req.version != kLookupInterfaceVersion) return LookupStatus::kVersionMismatch;
  if (req.request_id.empty()) return LookupStatus::kInvalidRequestId;
  std::vector<uint32_t> cps;
  if (!DecodeUtf8(req.text_utf8, &cps)) return LookupStatus::kInvalidRequest;
  if (cps.empty()) return LookupStatus::kEmptyInput;
  bool only_space = true;
  for (uint32_t cp : cps)
    if (!IsLookupWhitespace(cp)) { only_space = false; break; }
  if (only_space) return LookupStatus::kEmptyInput;
  bool source_ok = false;
  for (const auto& s : allowed_sources)
    if (s == req.source) source_ok = true;
  if (!source_ok) return LookupStatus::kUnknownSource;
  if (req.text_utf8.size() > kMaxLookupUtf8Bytes) return LookupStatus::kTooLarge;
  return LookupStatus::kOk;
}

LookupStatus EvaluateDirectSelection(const std::wstring& selection_utf16,
                                     bool restricted_target) {
  if (restricted_target) return LookupStatus::kRestrictedTarget;
  if (selection_utf16.empty()) return LookupStatus::kEmptySelection;
  // Count UTF-8 bytes of UTF-16 sequence including surrogate pairs; a lone
  // surrogate cannot be encoded and is refused before any transport.
  size_t bytes = 0;
  bool only_space = true;
  for (size_t i = 0; i < selection_utf16.size(); ++i) {
    uint32_t cp = static_cast<unsigned>(selection_utf16[i]);
    if (cp >= 0xD800 && cp <= 0xDBFF) {
      if (i + 1 >= selection_utf16.size() ||
          static_cast<unsigned>(selection_utf16[i + 1]) < 0xDC00 ||
          static_cast<unsigned>(selection_utf16[i + 1]) > 0xDFFF)
        return LookupStatus::kInvalidRequest;
      cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<unsigned>(selection_utf16[++i]) - 0xDC00);
    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
      return LookupStatus::kInvalidRequest;
    }
    if (!IsLookupWhitespace(cp)) only_space = false;
    bytes += cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
  }
  if (only_space) return LookupStatus::kEmptySelection;
  if (bytes > kMaxLookupUtf8Bytes) return LookupStatus::kTooLarge;
  return LookupStatus::kOk;
}

LookupResult ParseLookupResponse(const std::string& json_body,
                                 const std::string& expected_request_id) {
  LookupResult out;
  LookupJson root;
  JParser p(json_body);
  if (!p.Parse(&root) || root.type != LookupJson::Obj) return out;
  const LookupJson* ver = root.Find("version");
  if (!ver || ver->type != LookupJson::Str || ver->str != kLookupInterfaceVersion) {
    out.status = LookupStatus::kVersionMismatch;
    return out;
  }
  const std::string rid = root.StrVal("request_id");
  if (rid.empty() || expected_request_id.empty() || rid != expected_request_id)
    return out;

  const std::string st = root.StrVal("status");
  if (st == "unauthorized") { out.status = LookupStatus::kUnauthorized; return out; }
  if (st == "version_mismatch") { out.status = LookupStatus::kVersionMismatch; return out; }
  if (st == "timeout") { out.status = LookupStatus::kTimeout; return out; }
  if (st == "invalid_input") { out.status = LookupStatus::kInvalidRequest; return out; }
  if (st == "source_unavailable") { out.status = LookupStatus::kSourceUnavailable; return out; }

  const LookupJson* items = root.Find("items");
  if (st == "not_found") {
    if (!items || items->type != LookupJson::Arr || !items->arr.empty()) return out;
    out.status = LookupStatus::kNotFound;
    return out;
  }
  if (st != "ok" || !items || items->type != LookupJson::Arr) return out;
  if (items->arr.empty()) { out.status = LookupStatus::kNotFound; return out; }
  if (items->arr.size() > kMaxLookupResults) return out;

  std::vector<LookupItem> parsed;
  for (const auto& j : items->arr) {
    if (j.type != LookupJson::Obj) return out;
    LookupItem it;
    it.entry_id = j.StrVal("entry_id");
    it.category = j.StrVal("category");
    it.headword = j.StrVal("headword");
    it.gloss = j.StrVal("gloss");
    const LookupJson* src = j.Find("source");
    if (!src || src->type != LookupJson::Obj) return out;
    it.source_id = src->StrVal("source_id");
    it.resource_id = src->StrVal("resource_id");
    it.resource_version = src->StrVal("resource_version");
    it.locator = src->StrVal("locator");
    if (it.entry_id.empty() || it.category.empty() || it.headword.empty() ||
        it.source_id.empty() || it.resource_id.empty() ||
        it.resource_version.empty() || it.locator.empty())
      return out;
    parsed.push_back(std::move(it));
  }
  out.items = std::move(parsed);
  out.status = LookupStatus::kOk;
  return out;
}

std::string BuildLookupRequestJson(const LookupRequest& req) {
  return "{\"version\":\"" + JsonEscape(req.version) +
         "\",\"request_id\":\"" + JsonEscape(req.request_id) +
         "\",\"source\":\"" + JsonEscape(req.source) +
         "\",\"text\":\"" + JsonEscape(req.text_utf8) + "\"}";
}

void LookupRequestGate::Begin(uint64_t session, const std::string& request_id,
                              const std::string& source, uint64_t focus_generation) {
  active_ = true;
  consumed_ = false;
  session_ = session;
  request_id_ = request_id;
  source_ = source;
  query_generation_ = focus_generation;
  focus_generation_ = focus_generation;
}
void LookupRequestGate::Close() {
  active_ = false;
  consumed_ = true;
}
void LookupRequestGate::SetFocusGeneration(uint64_t focus_generation) {
  focus_generation_ = focus_generation;
}
bool LookupRequestGate::ShouldApply(uint64_t session, const std::string& request_id,
                                    const std::string& source, uint64_t focus_generation) {
  if (!active_ || consumed_ || session != session_ || request_id != request_id_ ||
      source != source_ || focus_generation != query_generation_ ||
      focus_generation != focus_generation_)
    return false;
  consumed_ = true;
  return true;
}

bool ShouldReturnLookupFocus(bool original_target_valid,
                             bool lookup_owns_foreground,
                             bool user_switched_elsewhere) {
  return original_target_valid && lookup_owns_foreground && !user_switched_elsewhere;
}

bool IsLookupShortcutChord(unsigned vk, bool ctrl, bool shift, bool alt, bool win,
                           bool repeat) {
  return vk == 0x4C /* VK_L */ && ctrl && shift && !alt && !win && !repeat;
}

const wchar_t* LookupStatusMessage(LookupStatus status) {
  switch (status) {
    case LookupStatus::kOk: return L"命中";
    case LookupStatus::kNotFound: return L"未找到词条（未命中）";
    case LookupStatus::kEmptyInput: return L"请输入要查询的文字";
    case LookupStatus::kEmptySelection: return L"当前没有选区文字，未发送查询";
    case LookupStatus::kTooLarge: return L"查询文字超过 512 UTF-8 字节上限，未发送";
    case LookupStatus::kUnknownSource: return L"所选来源当前不可用或未授权";
    case LookupStatus::kInvalidRequest: return L"查询请求无效";
    case LookupStatus::kInvalidRequestId: return L"查询关联 ID 无效";
    case LookupStatus::kVersionMismatch: return L"快查接口版本不兼容";
    case LookupStatus::kUnauthorized: return L"快查来源未授权此应用调用";
    case LookupStatus::kSourceUnavailable: return L"快查来源暂不可用";
    case LookupStatus::kTimeout: return L"快查请求超时，可重试";
    case LookupStatus::kInvalidResponse: return L"快查响应格式或出处不完整，已丢弃";
    case LookupStatus::kRestrictedTarget: return L"受限编辑目标不允许快查，未发送";
  }
  return L"快查不可用";
}

}  // namespace autoime
