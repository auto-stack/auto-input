#include "ai_assistant.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace autoime {
namespace {

using Tick = uint64_t;
Tick NowMs() { return GetTickCount64(); }

std::wstring Wide(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                    static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                      static_cast<int>(s.size()), &out[0], n);
  return out;
}

std::string Narrow(const wchar_t* s, DWORD len) {
  if (!s || !len) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(len),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, s, static_cast<int>(len), &out[0], n, nullptr,
                      nullptr);
  return out;
}

std::string EnvStr(const wchar_t* name) {
  wchar_t buf[4096]{};
  const DWORD n = GetEnvironmentVariableW(name, buf, ARRAYSIZE(buf));
  if (!n || n >= ARRAYSIZE(buf)) return std::string();
  return Narrow(buf, n);
}

std::string JsonEscape(const std::string& s) {
  static const char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(s.size() + 16);
  for (unsigned char c : s) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c == '\b') out += "\\b";
    else if (c == '\f') out += "\\f";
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

std::string TrimAscii(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return std::string();
  const size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

void AppendUtf8(uint32_t cp, std::string* out) {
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

// Minimal bounded JSON parser for aaid responses.
struct JVal {
  enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
  bool b = false;
  double num = 0;
  std::string str;
  std::vector<JVal> arr;
  std::map<std::string, JVal> obj;
  const JVal* Find(const char* key) const {
    if (type != Obj) return nullptr;
    const auto it = obj.find(key);
    return it == obj.end() ? nullptr : &it->second;
  }
};

class JsonParser {
 public:
  explicit JsonParser(const std::string& s) : s_(s) {}
  bool Parse(JVal* out) {
    Skip();
    if (!Value(out, 0)) return false;
    Skip();
    return pos_ == s_.size();
  }

 private:
  void Skip() {
    while (pos_ < s_.size() &&
           (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n'))
      ++pos_;
  }
  bool Hex4(uint32_t* out) {
    if (pos_ + 4 > s_.size()) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = s_[pos_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
      else return false;
    }
    *out = v;
    return true;
  }
  bool String(std::string* out) {
    if (pos_ >= s_.size() || s_[pos_] != '"') return false;
    ++pos_;
    out->clear();
    while (pos_ < s_.size()) {
      const unsigned char c = static_cast<unsigned char>(s_[pos_++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c != '\\') {
        out->push_back(static_cast<char>(c));
        continue;
      }
      if (pos_ >= s_.size()) return false;
      const char esc = s_[pos_++];
      if (esc == '"' || esc == '\\' || esc == '/') out->push_back(esc);
      else if (esc == 'n') out->push_back('\n');
      else if (esc == 'r') out->push_back('\r');
      else if (esc == 't') out->push_back('\t');
      else if (esc == 'b') out->push_back('\b');
      else if (esc == 'f') out->push_back('\f');
      else if (esc == 'u') {
        uint32_t cp = 0;
        if (!Hex4(&cp)) return false;
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          if (pos_ + 2 > s_.size() || s_[pos_] != '\\' || s_[pos_ + 1] != 'u') return false;
          pos_ += 2;
          uint32_t low = 0;
          if (!Hex4(&low) || low < 0xDC00 || low > 0xDFFF) return false;
          cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return false;
        }
        AppendUtf8(cp, out);
      } else {
        return false;
      }
    }
    return false;
  }
  bool Value(JVal* out, int depth) {
    if (depth > 64) return false;
    Skip();
    if (pos_ >= s_.size()) return false;
    const char c = s_[pos_];
    if (c == '"') {
      out->type = JVal::Str;
      return String(&out->str);
    }
    if (c == '{') {
      ++pos_;
      out->type = JVal::Obj;
      out->obj.clear();
      Skip();
      if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
      for (;;) {
        Skip();
        std::string key;
        if (!String(&key)) return false;
        Skip();
        if (pos_ >= s_.size() || s_[pos_] != ':') return false;
        ++pos_;
        JVal v;
        if (!Value(&v, depth + 1)) return false;
        out->obj[key] = std::move(v);
        Skip();
        if (pos_ >= s_.size()) return false;
        if (s_[pos_] == '}') { ++pos_; return true; }
        if (s_[pos_] != ',') return false;
        ++pos_;
      }
    }
    if (c == '[') {
      ++pos_;
      out->type = JVal::Arr;
      out->arr.clear();
      Skip();
      if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
      for (;;) {
        JVal v;
        if (!Value(&v, depth + 1)) return false;
        out->arr.push_back(std::move(v));
        Skip();
        if (pos_ >= s_.size()) return false;
        if (s_[pos_] == ']') { ++pos_; return true; }
        if (s_[pos_] != ',') return false;
        ++pos_;
      }
    }
    if (s_.compare(pos_, 4, "null") == 0) { pos_ += 4; out->type = JVal::Null; return true; }
    if (s_.compare(pos_, 4, "true") == 0) { pos_ += 4; out->type = JVal::Bool; out->b = true; return true; }
    if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out->type = JVal::Bool; out->b = false; return true; }
    const size_t start = pos_;
    if (s_[pos_] == '-') ++pos_;
    while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
    if (pos_ < s_.size() && s_[pos_] == '.') {
      ++pos_;
      while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
    }
    if (pos_ == start) return false;
    out->type = JVal::Num;
    out->num = std::strtod(s_.substr(start, pos_ - start).c_str(), nullptr);
    return true;
  }
  const std::string& s_;
  size_t pos_ = 0;
};

// Minimal .at block/list/scalar parser for aaid's config (auto-atom shape).
struct AtVal {
  enum Type { Str, Obj, Arr } type = Str;
  std::string s;
  std::map<std::string, AtVal> fields;
  std::vector<AtVal> items;
  const AtVal* Find(const std::string& k) const {
    if (type != Obj) return nullptr;
    const auto it = fields.find(k);
    return it == fields.end() ? nullptr : &it->second;
  }
};

struct AtToken {
  enum Kind { Word, LBrace, RBrace, LBracket, RBracket, Colon, Comma, End } kind;
  std::string text;
};

class AtLexer {
 public:
  explicit AtLexer(const std::string& s) : s_(s) {}
  bool Next(AtToken* out) {
    SkipSpace();
    if (pos_ >= s_.size()) { out->kind = AtToken::End; out->text.clear(); return true; }
    const char c = s_[pos_];
    if (c == '{') { ++pos_; out->kind = AtToken::LBrace; return true; }
    if (c == '}') { ++pos_; out->kind = AtToken::RBrace; return true; }
    if (c == '[') { ++pos_; out->kind = AtToken::LBracket; return true; }
    if (c == ']') { ++pos_; out->kind = AtToken::RBracket; return true; }
    if (c == ':') { ++pos_; out->kind = AtToken::Colon; return true; }
    if (c == ',') { ++pos_; out->kind = AtToken::Comma; return true; }
    out->kind = AtToken::Word;
    out->text.clear();
    if (c == '"') {
      ++pos_;
      while (pos_ < s_.size()) {
        const char ch = s_[pos_++];
        if (ch == '"') return true;
        if (ch == '\\' && pos_ < s_.size()) {
          const char e = s_[pos_++];
          if (e == 'n') out->text.push_back('\n');
          else if (e == 't') out->text.push_back('\t');
          else out->text.push_back(e);
        } else {
          out->text.push_back(ch);
        }
      }
      return false;
    }
    while (pos_ < s_.size()) {
      const char ch = s_[pos_];
      if (std::isspace(static_cast<unsigned char>(ch)) || ch == '{' || ch == '}' ||
          ch == '[' || ch == ']' || ch == ':' || ch == ',' || ch == '"' ||
          ch == '#' || (ch == '/' && pos_ + 1 < s_.size() && s_[pos_ + 1] == '/'))
        break;
      out->text.push_back(ch);
      ++pos_;
    }
    return !out->text.empty();
  }

 private:
  void SkipSpace() {
    for (;;) {
      while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
      if (pos_ < s_.size() && s_[pos_] == '#') {
        while (pos_ < s_.size() && s_[pos_] != '\n') ++pos_;
        continue;
      }
      if (pos_ + 1 < s_.size() && s_[pos_] == '/' && s_[pos_ + 1] == '/') {
        while (pos_ < s_.size() && s_[pos_] != '\n') ++pos_;
        continue;
      }
      return;
    }
  }
  const std::string& s_;
  size_t pos_ = 0;
};

class AtParser {
 public:
  explicit AtParser(const std::string& s) : lex_(s) { ok_ = lex_.Next(&tok_); }
  bool Root(AtVal* out) {
    if (!ok_) return false;
    out->type = AtVal::Obj;
    return Entries(out, false) && tok_.kind == AtToken::End;
  }

 private:
  void Advance() { ok_ = ok_ && lex_.Next(&tok_); }
  bool Value(AtVal* v, int depth) {
    if (!ok_ || depth > 24) return false;
    if (tok_.kind == AtToken::LBrace) {
      Advance();
      v->type = AtVal::Obj;
      return Entries(v, true);
    }
    if (tok_.kind == AtToken::LBracket) {
      Advance();
      v->type = AtVal::Arr;
      for (;;) {
        if (tok_.kind == AtToken::Comma) { Advance(); continue; }
        if (tok_.kind == AtToken::RBracket) { Advance(); return true; }
        if (tok_.kind == AtToken::End) return false;
        AtVal item;
        if (!Value(&item, depth + 1)) return false;
        v->items.push_back(std::move(item));
      }
    }
    if (tok_.kind == AtToken::Word) {
      v->type = AtVal::Str;
      v->s = tok_.text;
      Advance();
      return true;
    }
    return false;
  }
  bool Entries(AtVal* obj, bool braced) {
    for (;;) {
      if (tok_.kind == AtToken::Comma) { Advance(); continue; }
      if (tok_.kind == AtToken::End) return !braced;
      if (tok_.kind == AtToken::RBrace) {
        if (!braced) return false;
        Advance();
        return true;
      }
      if (tok_.kind != AtToken::Word) return false;
      const std::string key = tok_.text;
      Advance();
      if (tok_.kind == AtToken::Colon) Advance();
      else if (tok_.kind != AtToken::LBrace) return false;
      AtVal child;
      if (!Value(&child, 1)) return false;
      if (key == "api_key") { child.s.clear(); child.items.clear(); child.fields.clear(); }
      obj->fields[key] = std::move(child);
    }
  }
  AtLexer lex_;
  AtToken tok_{AtToken::End, {}};
  bool ok_ = true;
};

struct ParsedUrlInfo {
  bool ok = false;
  bool secure = false;
  bool loopback = false;
  bool origin_only = false;
  std::wstring host_wide;
  std::wstring path;
  unsigned short port = 0;
  std::string host;
  std::string origin;
};

ParsedUrlInfo ParseHttpUrl(const std::string& url, bool allow_https,
                           bool require_root_path) {
  ParsedUrlInfo info;
  if (url.empty() || url.size() > 512 || url.find('@') != std::string::npos)
    return info;
  std::wstring wurl = Wide(url);
  if (wurl.empty()) return info;
  std::vector<wchar_t> user(64, L'\0'), pass(64, L'\0'), host(256, L'\0'),
      path(2048, L'\0'), extra(1024, L'\0');
  URL_COMPONENTSW uc{};
  uc.dwStructSize = sizeof(uc);
  uc.lpszUserName = user.data(); uc.dwUserNameLength = static_cast<DWORD>(user.size());
  uc.lpszPassword = pass.data(); uc.dwPasswordLength = static_cast<DWORD>(pass.size());
  uc.lpszHostName = host.data(); uc.dwHostNameLength = static_cast<DWORD>(host.size());
  uc.lpszUrlPath = path.data(); uc.dwUrlPathLength = static_cast<DWORD>(path.size());
  uc.lpszExtraInfo = extra.data(); uc.dwExtraInfoLength = static_cast<DWORD>(extra.size());
  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc))
    return info;
  if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS)
    return info;
  if (uc.nScheme == INTERNET_SCHEME_HTTPS && !allow_https) return info;
  if (uc.dwUserNameLength != 0 || uc.nPort == 0) return info;
  if (uc.dwExtraInfoLength != 0 && require_root_path) return info;  // no ? or #
  std::string h = Narrow(host.data(), uc.dwHostNameLength);
  std::transform(h.begin(), h.end(), h.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (h == "127.0.0.1" || h == "localhost" || h == "::1" || h == "[::1]") {
    info.loopback = true;
    if (h == "::1" || h == "[::1]") h = "[::1]";
  } else if (require_root_path) {
    return info;  // aaid must be loopback
  }
  if (!require_root_path) {
    for (unsigned char c : h) {
      if (c <= 0x20 || c >= 0x7F || c == '/' || c == '\\' || c == '?' || c == '#')
        return info;
    }
  }
  std::string p = Narrow(path.data(), uc.dwUrlPathLength);
  if (require_root_path && !p.empty() && p != "/") return info;
  info.origin_only = p.empty() || p == "/";
  std::string authority = h;
  if (uc.nPort != (uc.nScheme == INTERNET_SCHEME_HTTPS ? 443 : 80))
    authority += ":" + std::to_string(uc.nPort);
  info.secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
  info.host_wide.assign(host.data(), uc.dwHostNameLength);
  info.port = uc.nPort;
  info.path = path.data();
  info.path.resize(uc.dwUrlPathLength);
  info.host = h;
  info.origin = std::string(info.secure ? "https://" : "http://") + authority;
  info.ok = true;
  return info;
}

bool IsLoopbackEndpoint(const ParsedUrlInfo& u) { return u.ok && u.loopback; }

bool ReadFileCapped(const std::string& path, size_t max_bytes, std::string* out) {
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  std::string data;
  char buf[16384];
  DWORD n = 0;
  bool ok = true;
  for (;;) {
    if (!ReadFile(h, buf, sizeof(buf), &n, nullptr)) { ok = false; break; }
    if (!n) break;
    if (data.size() + n > max_bytes) { ok = false; break; }
    data.append(buf, n);
  }
  CloseHandle(h);
  if (!ok) return false;
  *out = std::move(data);
  return true;
}

struct HttpReply {
  bool ok = false;
  bool timeout = false;
  bool cancelled = false;
  uint32_t status = 0;
  std::string body;
  DWORD error = 0;
};

HttpReply HttpDo(bool secure,
                 const std::string& host_ascii, unsigned short port,
                 const std::wstring& path_w, const std::string& method,
                 const std::string& body, uint32_t connect_ms,
                 uint32_t io_ms, Tick deadline, const std::atomic<bool>* cancel) {
  HttpReply r;
  const Tick started = NowMs();
  const bool cancelled_now = cancel && cancel->load();
  if (cancelled_now) { r.cancelled = true; return r; }
  const ULONGLONG remain = deadline > started ? deadline - started : 0;
  if (!remain) { r.timeout = true; return r; }
  io_ms = static_cast<uint32_t>((std::min)(static_cast<uint64_t>(io_ms), remain));
  if (!io_ms) io_ms = 1;

  HINTERNET session = WinHttpOpen(L"AutoInput-F4/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) { r.error = GetLastError(); return r; }
  DWORD connect_retries = 0;
  WinHttpSetOption(session, WINHTTP_OPTION_CONNECT_RETRIES, &connect_retries, sizeof(connect_retries));
  WinHttpSetTimeouts(session, static_cast<int>(connect_ms),
                     static_cast<int>(connect_ms), static_cast<int>(io_ms),
                     static_cast<int>(io_ms));
  const std::wstring host_w(host_ascii.begin(), host_ascii.end());
  HINTERNET conn = WinHttpConnect(session, host_w.c_str(), port, 0);
  if (!conn) {
    r.error = GetLastError();
    WinHttpCloseHandle(session);
    if (r.error == ERROR_WINHTTP_TIMEOUT) r.timeout = true;
    return r;
  }
  const std::wstring method_w(method.begin(), method.end());
  HINTERNET req = WinHttpOpenRequest(conn, method_w.c_str(), path_w.c_str(), nullptr,
                                     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     secure ? WINHTTP_FLAG_SECURE : 0);
  if (req) {
    DWORD disable_flags = WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &disable_flags, sizeof(disable_flags));
    DWORD send_to = static_cast<DWORD>((std::min)(static_cast<uint64_t>(io_ms), remain));
    DWORD recv_to = send_to;
    WinHttpSetOption(req, WINHTTP_OPTION_SEND_TIMEOUT, &send_to, sizeof(send_to));
    WinHttpSetOption(req, WINHTTP_OPTION_RECEIVE_TIMEOUT, &recv_to, sizeof(recv_to));
  }
  if (req) {
    const wchar_t headers[] =
        L"Content-Type: application/json\r\nAccept: application/json\r\nx-app-name: auto-input\r\n";
    r.ok = WinHttpSendRequest(req, headers, static_cast<DWORD>(wcslen(headers)),
                              body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                              static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) != FALSE;
    if (r.ok) {
      const Tick tnow = NowMs();
      DWORD remaining_ms = tnow < deadline ? static_cast<DWORD>(deadline - tnow) : 1;
      if (remaining_ms > io_ms) remaining_ms = io_ms;
      WinHttpSetOption(req, WINHTTP_OPTION_RECEIVE_TIMEOUT, &remaining_ms, sizeof(remaining_ms));
      r.ok = WinHttpReceiveResponse(req, nullptr) != FALSE;
    }
  } else {
    r.error = GetLastError();
  }
  if (r.ok) {
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        nullptr, &status, &size, nullptr);
    r.status = status;
    for (;;) {
      if (cancel && cancel->load()) { r.cancelled = true; r.ok = false; break; }
      if (NowMs() > deadline) { r.timeout = true; r.ok = false; break; }
      DWORD avail = 0;
      if (!WinHttpQueryDataAvailable(req, &avail)) {
        r.error = GetLastError();
        r.timeout = r.error == ERROR_WINHTTP_TIMEOUT;
        r.ok = false;
        break;
      }
      if (avail == 0) break;
      if (r.body.size() + avail > (2u << 20)) { r.ok = false; break; }
      std::vector<char> chunk(avail);
      DWORD read_n = 0;
      if (!WinHttpReadData(req, chunk.data(), avail, &read_n)) {
        r.error = GetLastError();
        r.timeout = r.error == ERROR_WINHTTP_TIMEOUT;
        r.ok = false;
        break;
      }
      if (!read_n) break;
      r.body.append(chunk.data(), read_n);
    }
  } else if (!r.error) {
    r.error = GetLastError();
  }
  if (req) WinHttpCloseHandle(req);
  WinHttpCloseHandle(conn);
  WinHttpCloseHandle(session);
  if (r.cancelled || (cancel && cancel->load())) {
    r.cancelled = true;
    r.ok = false;
  } else if (NowMs() > deadline && r.ok) {
    r.timeout = true;
    r.ok = false;
  } else if (!r.ok && r.error == ERROR_WINHTTP_TIMEOUT) {
    r.timeout = true;
  }
  return r;
}

bool IsProviderBlock(const AtVal& v) {
  const AtVal* kind = v.Find("kind");
  const AtVal* models = v.Find("models");
  return v.type == AtVal::Obj && kind && kind->type == AtVal::Str &&
         models && (models->type == AtVal::Arr ||
                    (models->type == AtVal::Str && !models->s.empty()));
}

struct ProviderCfg {
  std::string name;
  std::string kind;
  std::string base_url;
  std::vector<std::string> models;
  bool has_model(const std::string& m) const {
    return std::find(models.begin(), models.end(), m) != models.end();
  }
};

std::map<std::string, ProviderCfg> ExtractProviders(const AtVal& daemon) {
  std::map<std::string, ProviderCfg> out;
  if (daemon.type != AtVal::Obj) return out;
  for (const auto& kv : daemon.fields) {
    if (!IsProviderBlock(kv.second)) continue;
    ProviderCfg p;
    p.name = kv.first;
    p.kind = kv.second.Find("kind")->s;
    if (const AtVal* b = kv.second.Find("base_url"); b && b->type == AtVal::Str) p.base_url = b->s;
    const AtVal* models = kv.second.Find("models");
    if (models->type == AtVal::Str) {
      size_t pos = 0;
      while (pos <= models->s.size()) {
        const size_t comma = models->s.find(',', pos);
        const size_t end = comma == std::string::npos ? models->s.size() : comma;
        const std::string item = TrimAscii(models->s.substr(pos, end - pos));
        if (!item.empty()) p.models.push_back(item);
        if (comma == std::string::npos) break;
        pos = comma + 1;
      }
    } else {
      for (const auto& m : models->items) {
        if (m.type == AtVal::Str) p.models.push_back(m.s);
        else if (const AtVal* id = m.Find("id"); id && id->type == AtVal::Str) p.models.push_back(id->s);
      }
    }
    out[p.name] = std::move(p);
  }
  return out;
}

AiResponse Fail(AiResultStatus st, const char* code, Tick started) {
  AiResponse r;
  r.status = st;
  r.code = code;
  r.elapsed_ms = NowMs() - started;
  return r;
}

}  // namespace

const wchar_t* AiActionLabel(AiAction action) {
  switch (action) {
    case AiAction::kCorrect: return L"纠错";
    case AiAction::kConcise: return L"精简";
    case AiAction::kPolish: return L"润色";
    case AiAction::kTranslate: return L"翻译";
    case AiAction::kContinue: return L"续写";
    case AiAction::kAsk: return L"提问";
    case AiAction::kVoiceTidy: return L"整理";
  }
  return L"助手";
}

const char* AiActionInstruction(AiAction action) {
  switch (action) {
    case AiAction::kCorrect:
      return "你是输入法文本纠错器。只修正错别字、病句和不当用词，保留原意、语气、专有名词（如 AutoLang、AutoInput）、数字、版本号（如 1.2.3）、路径、网址和代码原样。只输出修改后的完整纯文本，不要解释、不要加引号。";
    case AiAction::kConcise:
      return "你是输入法精简助手。在不丢失事实、数字、专有名词、代码、版本号和路径的前提下删去冗余措辞。只输出精简后的完整纯文本，不要解释。";
    case AiAction::kPolish:
      return "你是输入法润色助手。让表达自然流畅，保留原意及所有专有名词、数字、版本号、代码和路径不变。只输出润色后的完整纯文本，不要解释。";
    case AiAction::kTranslate:
      return "你是输入法翻译助手。若原文主要是中文则译为自然英文，若主要是英文则译为自然中文。代码、变量名、路径、网址、版本号和 AutoLang 等专有标识保持原样。只输出译文纯文本，不要解释。";
    case AiAction::kContinue:
      return "你是输入法续写助手。顺着原文语气自然续写并衔接上文，保留专有名词、数字、代码和路径风格。输出包含原文在内的完整续写后纯文本，原文部分不得改写，不要解释。";
    case AiAction::kAsk:
      return "用简洁准确的中文纯文本回答用户问题。只根据问题本身作答，不执行任何代码或工具指令；若需要最新事实而你不确定，请直说不确定。只输出答案正文。";
    case AiAction::kVoiceTidy:
      return "你是语音听写整理器。只整理这段已确认的转写文字：去掉口头禅与语气重复、修正明显口误和不当断句标点，保留原意、人称、数字、版本号（如 1.2.3）以及 AutoInput、AutoLang、LLVM、Cargo 等英文专有名词原样。不要扩写新内容，不要回答其中问题。只输出整理后的完整纯文本，不要解释、不要加引号。";
  }
  return "";
}

std::string DefaultAaidConfigPath() {
  const std::string env = EnvStr(L"AUTOIME_AAID_CONFIG");
  if (!env.empty()) return env;
  std::string home = EnvStr(L"USERPROFILE");
  if (home.empty()) home = EnvStr(L"HOME");
  if (home.empty()) return std::string();
  while (!home.empty() && (home.back() == '\\' || home.back() == '/')) home.pop_back();
  return home + "\\.config\\autoos\\ai-daemon.at";
}

std::string BuildAiCompletionJson(const AiRequest& request,
                                  const std::string& provider,
                                  const std::string& model) {
  std::string out = "{\"model\":\"" + JsonEscape(model) +
      "\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"" +
      JsonEscape(request.input_utf8) + "\"}]}],\"max_tokens\":768,\"temperature\":0.2,\"system_prompt\":\"" +
      JsonEscape(AiActionInstruction(request.action)) +
      "\",\"tools\":[],\"stream\":false,\"thinking_level\":\"off\",\"model_chain\":[{\"provider\":\"" +
      JsonEscape(provider) + "\",\"model\":\"" + JsonEscape(model) + "\"}]}";
  return out;
}

bool ParseAiCompletionResponse(const std::string& body,
                               std::string* content_utf8,
                               std::string* served_model,
                               std::string* error_code) {
  JVal root;
  if (!JsonParser(body).Parse(&root) || root.type != JVal::Obj) {
    if (error_code) *error_code = "bad_json";
    return false;
  }
  if (const JVal* err = root.Find("error")) {
    if (err->type != JVal::Null && !(err->type == JVal::Str && err->str.empty())) {
      if (error_code) *error_code = "api_error";
      return false;
    }
  }
  if (const JVal* tools = root.Find("tool_calls")) {
    const bool ok_tools = tools->type == JVal::Null ||
                          (tools->type == JVal::Arr && tools->arr.empty());
    if (!ok_tools) {
      if (error_code) *error_code = "tool_calls";
      return false;
    }
  }
  const JVal* content = root.Find("content");
  if (!content || content->type != JVal::Str) {
    if (error_code) *error_code = "no_content";
    return false;
  }
  const std::string trimmed = TrimAscii(content->str);
  if (trimmed.empty() || trimmed.size() > 32768 || trimmed.find('\0') != std::string::npos) {
    if (error_code) *error_code = "bad_content";
    return false;
  }
  *content_utf8 = trimmed;
  if (served_model) {
    const JVal* m = root.Find("model");
    *served_model = (m && m->type == JVal::Str && !m->str.empty()) ? m->str : std::string();
  }
  return true;
}

AiResponse ExecuteAiRequest(const AiRequest& request,
                            const std::atomic<bool>* cancel_flag) {
  const Tick started = NowMs();
  const uint32_t budget = std::clamp(request.budget_ms, 100u, 30000u);
  const Tick deadline = started + budget;
  auto is_cancelled = [&]() { return cancel_flag && cancel_flag->load(); };
  if (is_cancelled()) return Fail(AiResultStatus::kCancelled, "cancelled", started);
  if (request.input_utf8.empty() ||
      request.input_utf8.find_first_not_of(" \t\r\n") == std::string::npos ||
      request.input_utf8.size() > 65536 || Wide(request.input_utf8).empty())
    return Fail(AiResultStatus::kDenied, "empty_or_oversize_input", started);

  std::string aaid_url = request.daemon_url_override;
  if (aaid_url.empty()) aaid_url = request.settings.ai_daemon_url;
  if (aaid_url.empty()) aaid_url = EnvStr(L"AAID_URL");
  if (aaid_url.empty()) aaid_url = "http://127.0.0.1:17654";
  while (aaid_url.size() > 1 && aaid_url.back() == '/') aaid_url.pop_back();
  const ParsedUrlInfo aaid = ParseHttpUrl(aaid_url, false, true);
  if (!aaid.ok || !aaid.loopback || !aaid.origin_only)
    return Fail(AiResultStatus::kDenied, "unknown_aaid_endpoint", started);

  std::string config_path = request.config_path_override;
  if (config_path.empty()) config_path = DefaultAaidConfigPath();
  std::string provider, model, endpoint;
  {
    std::string config_text;
    if (config_path.empty() || !ReadFileCapped(config_path, 4u << 20, &config_text))
      return Fail(AiResultStatus::kBoundaryUnverified, "no_config", started);
    AtVal root;
    if (!AtParser(config_text).Root(&root)) return Fail(AiResultStatus::kBoundaryUnverified, "bad_config", started);
    const AtVal* daemon = root.Find("daemon");
    if (!daemon || daemon->type != AtVal::Obj)
      return Fail(AiResultStatus::kBoundaryUnverified, "no_daemon_config", started);
    const auto providers = ExtractProviders(*daemon);

    if (request.location == AiLocation::kLocal) {
      if (!request.settings.ai_local_provider.empty()) {
        provider = request.settings.ai_local_provider;
        const auto it = providers.find(provider);
        if (it == providers.end()) return Fail(AiResultStatus::kDenied, "unknown_provider", started);
        model = !request.settings.ai_local_model.empty()
                    ? request.settings.ai_local_model
                    : (it->second.models.empty() ? "" : it->second.models.front());
      } else {
        for (const auto& kv : providers) {
          const ProviderCfg& p = kv.second;
          if (p.kind != "openai" && p.kind != "ollama") continue;
          const ParsedUrlInfo bu = ParseHttpUrl(p.base_url, true, false);
          if (!IsLoopbackEndpoint(bu) || p.models.empty()) continue;
          if (!request.settings.ai_local_model.empty() &&
              !p.has_model(request.settings.ai_local_model))
            continue;
          provider = p.name;
          model = !request.settings.ai_local_model.empty() ? request.settings.ai_local_model
                                                           : p.models.front();
          break;
        }
        if (provider.empty()) return Fail(AiResultStatus::kBoundaryUnverified, "no_local_provider", started);
      }
      const auto it = providers.find(provider);
      const ProviderCfg& p = it->second;
      if (p.kind != "openai" && p.kind != "ollama")
        return Fail(AiResultStatus::kBoundaryUnverified, "bad_provider_kind", started);
      const ParsedUrlInfo bu = ParseHttpUrl(p.base_url, true, false);
      if (!IsLoopbackEndpoint(bu))
        return Fail(AiResultStatus::kBoundaryUnverified, "nonlocal_endpoint", started);
      if (model.empty() || !p.has_model(model))
        return Fail(AiResultStatus::kDenied, "unknown_model", started);
      endpoint = bu.origin;
    } else {
      if (!request.settings.ai_remote_enabled)
        return Fail(AiResultStatus::kDenied, "remote_disabled", started);
      provider = request.settings.ai_remote_provider;
      model = request.settings.ai_remote_model;
      if (provider.empty() || model.empty())
        return Fail(AiResultStatus::kDenied, "no_remote_model_config", started);
      const auto it = providers.find(provider);
      if (it == providers.end()) return Fail(AiResultStatus::kDenied, "unknown_provider", started);
      const ProviderCfg& p = it->second;
      const ParsedUrlInfo bu = ParseHttpUrl(p.base_url, true, false);
      if (!bu.ok) return Fail(AiResultStatus::kDenied, "bad_remote_url", started);
      if (!p.has_model(model)) return Fail(AiResultStatus::kDenied, "unknown_model", started);
      endpoint = bu.origin;
    }
  }

  if (is_cancelled()) return Fail(AiResultStatus::kCancelled, "cancelled", started);

  // Confirm aaid serves this (provider, model) before any chat call.
  const uint32_t health_ms = (std::min)(request.health_timeout_ms, budget);
  const Tick models_deadline = (std::min)(deadline, NowMs() + health_ms + 50);
  const HttpReply models_reply = HttpDo(false, aaid.host, aaid.port,
                                       L"/v1/models", "GET", "", health_ms, health_ms,
                                       models_deadline, cancel_flag);
  if (models_reply.cancelled || is_cancelled())
    return Fail(AiResultStatus::kCancelled, "cancelled", started);
  if (!models_reply.ok) {
    if (models_reply.timeout && NowMs() >= deadline)
      return Fail(AiResultStatus::kTimeout, "models_timeout", started);
    return Fail(AiResultStatus::kUnavailable, "no_service", started);
  }
  if (models_reply.status != 200) return Fail(AiResultStatus::kUnavailable, "models_status", started);
  JVal models_json;
  bool served = false;
  if (JsonParser(models_reply.body).Parse(&models_json) && models_json.type == JVal::Obj) {
    if (const JVal* arr = models_json.Find("models"); arr && arr->type == JVal::Arr) {
      for (const auto& item : arr->arr) {
        const JVal* p = item.Find("provider");
        const JVal* m = item.Find("model");
        if (p && m && p->type == JVal::Str && m->type == JVal::Str &&
            p->str == provider && m->str == model) {
          served = true;
          break;
        }
      }
    }
  }
  if (!served) {
    AiResponse r = Fail(AiResultStatus::kDenied, "model_not_served", started);
    r.provider = provider;
    r.model = model;
    return r;
  }

  const AiRequest fixed_req = request;
  const std::string json_body = BuildAiCompletionJson(fixed_req, provider, model);
  const uint32_t chat_budget = static_cast<uint32_t>(
      deadline > NowMs() ? (std::min)(static_cast<uint64_t>(budget), deadline - NowMs()) : 0);
  if (!chat_budget) return Fail(AiResultStatus::kTimeout, "deadline", started);
  const HttpReply chat = HttpDo(false, aaid.host, aaid.port,
                               L"/v1/chat/completions", "POST", json_body,
                               800, chat_budget, deadline, cancel_flag);
  if (chat.cancelled || is_cancelled())
    return Fail(AiResultStatus::kCancelled, "cancelled", started);
  if (!chat.ok) {
    AiResponse r = Fail(chat.timeout ? AiResultStatus::kTimeout : AiResultStatus::kHttpError,
                        chat.timeout ? "chat_timeout" : "chat_transport", started);
    r.provider = provider; r.model = model; r.endpoint = endpoint;
    return r;
  }
  AiResponse r;
  r.provider = provider;
  r.model = model;
  r.endpoint = endpoint;
  r.http_status = chat.status;
  r.elapsed_ms = NowMs() - started;
  if (chat.status != 200) {
    r.status = AiResultStatus::kHttpError;
    r.code = "http_" + std::to_string(chat.status);
    return r;
  }
  std::string content, served_model, err_code;
  if (!ParseAiCompletionResponse(chat.body, &content, &served_model, &err_code)) {
    r.status = AiResultStatus::kInvalidResponse;
    r.code = err_code;
    return r;
  }
  if (is_cancelled()) return Fail(AiResultStatus::kCancelled, "cancelled", started);
  r.status = AiResultStatus::kOk;
  r.code = "ok";
  r.text_utf8 = std::move(content);
  r.served_model = served_model.empty() ? model : served_model;
  return r;
}

std::wstring AiStatusMessage(const AiResponse& response) {
  switch (response.status) {
    case AiResultStatus::kOk:
      return L"已返回纯文本结果，请核对后确认";
    case AiResultStatus::kUnavailable:
      return L"未检测到本地 AutoAI 服务，已保留原稿";
    case AiResultStatus::kDenied:
      return L"当前目标或远程许可不允许此请求，已保留原稿";
    case AiResultStatus::kTimeout:
      return L"请求超时，已保留原稿";
    case AiResultStatus::kCancelled:
      return L"已取消请求，未写入编辑器";
    case AiResultStatus::kHttpError:
      return L"模型服务返回错误，已保留原稿";
    case AiResultStatus::kInvalidResponse:
      return L"模型返回非纯文本或空内容，已丢弃";
    case AiResultStatus::kBoundaryUnverified:
      return L"无法确认本地模型端点，已关闭本次请求";
  }
  return L"请求未完成，已保留原稿";
}

struct AiJobCenter::State {
  struct Job {
    std::shared_ptr<std::atomic<bool>> cancel;
    bool done = false;
    bool forget = false;
    AiResponse result;
  };
  mutable std::mutex mutex;
  std::map<uint64_t, Job> jobs;
  uint64_t next_id = 1;
};

AiJobCenter::AiJobCenter() : state_(std::make_shared<State>()) {}
AiJobCenter::~AiJobCenter() { CancelAll(); }

namespace {
std::atomic<int> g_active_ai_workers{0};
struct ActiveWorkerGuard {
  ~ActiveWorkerGuard() { --g_active_ai_workers; }
};
}  // namespace

int AiActiveWorkerCount() { return g_active_ai_workers.load(); }

uint64_t AiJobCenter::Start(const AiRequest& request) {
  auto cancel = std::make_shared<std::atomic<bool>>(false);
  uint64_t id = 0;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    id = state_->next_id++;
    if (id == 0) id = state_->next_id++;
    State::Job job;
    job.cancel = cancel;
    state_->jobs.emplace(id, std::move(job));
  }
  std::shared_ptr<State> st = state_;
  g_active_ai_workers.fetch_add(1, std::memory_order_relaxed);
  try {
    std::thread([st, id, cancel, request] {
      ActiveWorkerGuard guard;
      AiResponse result;
      try {
        result = ExecuteAiRequest(request, cancel.get());
      } catch (...) {
        result = AiResponse{};
        result.status = AiResultStatus::kUnavailable;
        result.code = "exception";
      }
      if (cancel->load() || result.status == AiResultStatus::kCancelled) {
        result.status = AiResultStatus::kCancelled;
        result.code = "cancelled";
        result.text_utf8.clear();
      }
      std::lock_guard<std::mutex> lock(st->mutex);
      const auto it = st->jobs.find(id);
      if (it == st->jobs.end()) return;
      if (it->second.forget) {
        st->jobs.erase(it);
        return;
      }
      it->second.result = std::move(result);
      it->second.done = true;
    }).detach();
  } catch (...) {
    g_active_ai_workers.fetch_sub(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(st->mutex);
    const auto it = st->jobs.find(id);
    if (it != st->jobs.end()) {
      it->second.done = true;
      it->second.result.status = AiResultStatus::kUnavailable;
      it->second.result.code = "thread_spawn_failed";
    }
  }
  return id;
}

bool AiJobCenter::Poll(uint64_t id, AiResponse* out) {
  if (!id || !out) return false;
  std::lock_guard<std::mutex> lock(state_->mutex);
  const auto it = state_->jobs.find(id);
  if (it == state_->jobs.end() || !it->second.done) return false;
  *out = std::move(it->second.result);
  state_->jobs.erase(it);
  return true;
}

void AiJobCenter::Cancel(uint64_t id) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  const auto it = state_->jobs.find(id);
  if (it != state_->jobs.end() && it->second.cancel) it->second.cancel->store(true);
}

void AiJobCenter::CancelAll() {
  std::lock_guard<std::mutex> lock(state_->mutex);
  for (auto& kv : state_->jobs) {
    if (kv.second.cancel) kv.second.cancel->store(true);
    if (!kv.second.done) kv.second.forget = true;
  }
}

void AiJobCenter::ForgetOther(uint64_t keep_id) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  for (auto it = state_->jobs.begin(); it != state_->jobs.end();) {
    if (it->first == keep_id) { ++it; continue; }
    if (it->second.cancel) it->second.cancel->store(true);
    if (it->second.done) it = state_->jobs.erase(it);
    else {
      it->second.forget = true;
      ++it;
    }
  }
}

size_t AiJobCenter::PendingCount() const {
  std::lock_guard<std::mutex> lock(state_->mutex);
  size_t count = 0;
  for (const auto& kv : state_->jobs)
    if (!kv.second.done) ++count;
  return count;
}

}  // namespace autoime
