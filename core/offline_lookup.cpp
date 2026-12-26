#include "offline_lookup.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#endif

namespace autoime {
namespace {

constexpr size_t kMaxResourceBytes = 8u << 20;
constexpr size_t kMaxItemUnits = 4096;

bool IsValidUtf8(std::string_view text) {
  if (text.empty() || text.size() > kMaxResourceBytes ||
      text.find('\0') != std::string_view::npos)
    return false;
  const unsigned char* p = reinterpret_cast<const unsigned char*>(text.data());
  size_t i = 0;
  while (i < text.size()) {
    const unsigned char c = p[i];
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t len = 0;
    uint32_t cp = 0;
    uint32_t min_cp = 0;
    if ((c & 0xE0) == 0xC0) {
      len = 2;
      cp = c & 0x1F;
      min_cp = 0x80;
    } else if ((c & 0xF0) == 0xE0) {
      len = 3;
      cp = c & 0x0F;
      min_cp = 0x800;
    } else if ((c & 0xF8) == 0xF0) {
      len = 4;
      cp = c & 0x07;
      min_cp = 0x10000;
    } else {
      return false;
    }
    if (i + len > text.size()) return false;
    for (size_t j = 1; j < len; ++j) {
      if ((p[i + j] & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (p[i + j] & 0x3F);
    }
    if (cp < min_cp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
      return false;
    i += len;
  }
  return true;
}

#ifdef _WIN32
std::wstring DecodeUtf8Wide(std::string_view text) {
  if (text.empty() || text.size() > kMaxResourceBytes ||
      text.find('\0') != std::string_view::npos)
    return {};
  const int bytes = static_cast<int>(text.size());
  const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                        bytes, nullptr, 0);
  if (!units) return {};
  std::wstring wide(units, L'\0');
  if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes,
                           wide.data(), units))
    return {};
  return wide;
}
#endif

bool ReadResource(const std::string& dir_utf8, const char* name,
                  std::string* contents) {
  const std::filesystem::path dir_path = std::filesystem::u8path(dir_utf8);
  std::ifstream in(dir_path / std::filesystem::u8path(name),
                   std::ios::binary | std::ios::ate);
  if (!in) return false;
  const std::streamoff bytes = in.tellg();
  if (bytes <= 0 || bytes > static_cast<std::streamoff>(kMaxResourceBytes))
    return false;
  contents->resize(static_cast<size_t>(bytes));
  return in.seekg(0) && in.read(contents->data(), bytes) &&
         contents->find('\0') == std::string::npos;
}

bool NextLine(std::string_view* rest, std::string_view* line) {
  if (rest->empty()) return false;
  const size_t newline = rest->find('\n');
  *line = rest->substr(0, newline);
  rest->remove_prefix(newline == std::string_view::npos ? rest->size() : newline + 1);
  if (!line->empty() && line->back() == '\r') line->remove_suffix(1);
  return true;
}

struct ParsedConfig {
  RimeApi* api;
  RimeConfig config{};
  ~ParsedConfig() { if (config.ptr) api->config_close(&config); }
  bool Load(const std::string& yaml) {
    return api->config_init && api->config_load_string && api->config_close &&
           api->config_init(&config) && api->config_load_string(&config, yaml.c_str());
  }
};

}  // namespace

bool OfflineLookupCache::LoadStroke(const std::string& dir_utf8, RimeApi* api,
                                   Index* index) {
  std::string data;
  if (!ReadResource(dir_utf8, "stroke.dict.yaml", &data)) return false;
  std::string_view rest(data), line;
  while (NextLine(&rest, &line) && line != "...") {}
  if (line != "...") return false;
  ParsedConfig header{api};
  if (!api->config_get_cstring || !header.Load(data.substr(0, data.size() - rest.size())))
    return false;
  const char* name = api->config_get_cstring(&header.config, "name");
  if (!name || std::string_view(name) != "stroke") return false;

  Index parsed;
  while (NextLine(&rest, &line)) {
    const size_t content = line.find_first_not_of(" \t");
    if (content == std::string_view::npos || line[content] == '#') continue;
    const size_t tab = line.find('\t');
    if (content || tab == std::string_view::npos) return false;
    const auto text = line.substr(0, tab);
    const auto code = line.substr(tab + 1);
    // The bundle's sole malformed row. Never reinterpret its '6' as a stroke.
    if (text == "\U00020B5F" && code == "pznnn6zznzn") continue;
    if (code.empty() || !IsOfflineLookupCode(LookupKind::kStroke, code) ||
        !IsValidUtf8(text)) return false;
    const auto lead = static_cast<unsigned char>(text.front());
    // The pinned dictionary consists of one scalar per row (U+3007 or above).
    if (!((text.size() == 3 && lead >= 0xe3 && lead <= 0xef) ||
          (text.size() == 4 && lead >= 0xf0))) return false;
    auto& bucket = parsed[std::string(code)];
    if (std::find(bucket.begin(), bucket.end(), text) == bucket.end())
      bucket.emplace_back(text);
  }
  if (parsed.empty()) return false;
  *index = std::move(parsed);
  return true;
}

bool OfflineLookupCache::LoadSymbols(const std::string& dir_utf8, RimeApi* api,
                                     Index* index) {
  std::string data;
  if (!ReadResource(dir_utf8, "symbols.yaml", &data)) return false;

  constexpr std::string_view kKeyLead = "    '/";
  constexpr std::string_view kSafePrefix = "offline_code_";
  constexpr char kMap[] = "punctuator/symbols";
  std::string yaml;
  yaml.reserve(data.size());
  std::string_view rest(data), line;
  size_t rewrites = 0;
  bool in_punctuator = false, in_symbols = false;
  while (NextLine(&rest, &line)) {
    const size_t content = line.find_first_not_of(' ');
    if (content != std::string_view::npos && line[content] != '#') {
      if (content == 0) in_punctuator = line == "punctuator:";
      if (content <= 2) in_symbols = in_punctuator && line == "  symbols:";
    }
    if (in_symbols && line.substr(0, kKeyLead.size()) == kKeyLead) {
      const size_t end = line.find("':", kKeyLead.size());
      if (end == std::string_view::npos) return false;
      const auto code = line.substr(kKeyLead.size(), end - kKeyLead.size());
      if (code.empty() || !IsOfflineLookupCode(LookupKind::kSymbol, code))
        return false;
      yaml.append(line.substr(0, kKeyLead.size() - 1));
      yaml.append(kSafePrefix);
      yaml.append(line.substr(kKeyLead.size()));
      ++rewrites;
    } else {
      yaml.append(line);
    }
    yaml.push_back('\n');
  }

  ParsedConfig parsed{api};
  if (!api->config_begin_map || !api->config_next || !api->config_end ||
      !api->config_list_size || !api->config_get_cstring || !parsed.Load(yaml))
    return false;
  struct MapIterator {
    RimeApi* api;
    RimeConfigIterator value{};
    ~MapIterator() { api->config_end(&value); }
  } entries{api};
  if (!api->config_begin_map(&entries.value, &parsed.config, kMap)) return false;
  Index symbols;
  while (api->config_next(&entries.value)) {
    const std::string_view key = entries.value.key;
    if (key.substr(0, kSafePrefix.size()) != kSafePrefix) return false;
    const auto code = key.substr(kSafePrefix.size());
    if (code.empty() || !IsOfflineLookupCode(LookupKind::kSymbol, code))
      return false;
    const std::string path(entries.value.path);
    const size_t count = api->config_list_size(&parsed.config, path.c_str());
    if (!count) return false;
    auto [entry, inserted] = symbols.try_emplace(std::string(code));
    if (!inserted) return false;
    std::unordered_set<std::string> seen;
    for (size_t i = 0; i < count; ++i) {
      const auto member = path + "/@" + std::to_string(i);
      const char* value = api->config_get_cstring(&parsed.config, member.c_str());
      if (!value) return false;
      std::string text(value);
      if (!IsValidUtf8(text) || text.size() > kMaxItemUnits) return false;
      if (seen.insert(text).second) entry->second.push_back(std::move(text));
    }
  }
  if (!rewrites || symbols.size() != rewrites) return false;

  struct Alias { const char* name; const char* category; const char* value; };
  constexpr Alias kAliases[] = {
      {"dunhao", "bd", "\xE3\x80\x81"},
      {"jifen", "sx", "\xE2\x88\xAB"},
  };
  for (const auto& alias : kAliases) {
    const auto category = symbols.find(alias.category);
    if (category == symbols.end()) return false;
    const auto& members = category->second;
    const auto value = std::find(members.begin(), members.end(), alias.value);
    if (value == members.end() || !symbols.emplace(alias.name,
        std::vector<std::string>{*value}).second) return false;
  }
  *index = std::move(symbols);
  return true;
}

bool OfflineLookupCache::LookupUtf8(const std::string& shared_data_dir,
                                    RimeApi* api, LookupKind kind,
                                    const std::string& code, uint32_t page,
                                    std::vector<std::string>* items,
                                    bool* more) {
  items->clear();
  *more = false;
  if (!api || !IsOfflineLookupCode(kind, code)) return false;
  const bool stroke = kind == LookupKind::kStroke;
  auto& index = stroke ? stroke_ : symbols_;
  if (index.empty()) {
    if (shared_data_dir.empty() || !IsValidUtf8(shared_data_dir) ||
        !(stroke ? LoadStroke(shared_data_dir, api, &index)
                 : LoadSymbols(shared_data_dir, api, &index)))
      return false;
  }
  if (code.empty()) return true;
  const auto found = index.find(code);
  if (found == index.end()) return true;
  const auto& candidates = found->second;
  const uint64_t begin = static_cast<uint64_t>(page) * kOfflineLookupPageSize;
  if (begin >= candidates.size()) return true;
  const size_t offset = static_cast<size_t>(begin);
  const size_t count = (std::min)(candidates.size() - offset,
                                  static_cast<size_t>(kOfflineLookupPageSize));
  items->assign(candidates.begin() + offset, candidates.begin() + offset + count);
  *more = offset + count < candidates.size();
  return true;
}

#ifdef _WIN32
bool OfflineLookupCache::Lookup(const std::string& shared_data_dir, RimeApi* api,
                                LookupKind kind, const std::string& code,
                                uint32_t page, std::vector<std::wstring>* items,
                                bool* more) {
  items->clear();
  std::vector<std::string> utf8_items;
  if (!LookupUtf8(shared_data_dir, api, kind, code, page, &utf8_items, more))
    return false;
  items->reserve(utf8_items.size());
  for (const auto& s : utf8_items) {
    std::wstring wide = DecodeUtf8Wide(s);
    if (wide.empty()) {
      items->clear();
      *more = false;
      return false;
    }
    items->push_back(std::move(wide));
  }
  return true;
}
#endif

}  // namespace autoime
