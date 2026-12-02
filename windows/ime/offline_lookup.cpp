#include "offline_lookup.h"

#include <algorithm>
#include <filesystem>
#include <fstream>

#include <windows.h>

namespace autoime {
namespace {

// Bound the read before parsing; the pinned upstream files are much smaller.
constexpr size_t kMaxResourceBytes = 8u << 20;
constexpr size_t kMaxItemUnits = 4096;

std::wstring DecodeUtf8(std::string_view text) {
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

bool ReadResource(const std::wstring& dir, const wchar_t* name,
                  std::string* contents) {
  std::ifstream in(std::filesystem::path(dir) / name, std::ios::binary | std::ios::ate);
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
    return RIME_PROVIDED(api, config_init) &&
           RIME_PROVIDED(api, config_load_string) &&
           RIME_PROVIDED(api, config_close) &&
           api->config_init(&config) && api->config_load_string(&config, yaml.c_str());
  }
};

}  // namespace

bool OfflineLookupCache::LoadStroke(const std::wstring& dir, RimeApi* api,
                                    Index* index) {
  std::string data;
  if (!ReadResource(dir, L"stroke.dict.yaml", &data)) return false;
  std::string_view rest(data), line;
  while (NextLine(&rest, &line) && line != "...") {}
  if (line != "...") return false;
  ParsedConfig header{api};
  if (!RIME_PROVIDED(api, config_get_cstring) ||
      !header.Load(data.substr(0, data.size() - rest.size())))
    return false;
  const char* name = api->config_get_cstring(&header.config, "name");
  if (!name || std::string_view(name) != "stroke") return false;

  Index parsed;
  while (NextLine(&rest, &line)) {
    const size_t content = line.find_first_not_of(" \t");
    if (content == std::string_view::npos || line[content] == '#') continue;
    const size_t tab = line.find('\t');
    if (tab == std::string_view::npos || tab == 0 || content != 0) return false;
    const std::string_view text = line.substr(0, tab);
    const std::string_view code = line.substr(tab + 1);
    // One known malformed row in the pinned dictionary. Never reinterpret it
    // as a different code, or silently accept further malformed rows.
    if (text == "\U00020b5f" && code == "pznnn6zznzn") continue;
    if (code.empty() || !IsOfflineLookupCode(LookupKind::kStroke, code))
      return false;
    std::wstring item = DecodeUtf8(text);
    if (item.empty() || item.size() > kMaxItemUnits) return false;
    auto& bucket = parsed[std::string(code)];
    if (std::find(bucket.begin(), bucket.end(), item) == bucket.end())
      bucket.push_back(std::move(item));
  }
  if (parsed.empty()) return false;
  *index = std::move(parsed);
  return true;
}

bool OfflineLookupCache::LoadSymbols(const std::wstring& dir, RimeApi* api,
                                     Index* index) {
  std::string data;
  if (!ReadResource(dir, L"symbols.yaml", &data)) return false;

  // The C API treats '/' as a path separator, even when the YAML map key is
  // quoted. Rewrite only the pinned category-key spelling into a separate
  // namespace in memory. All YAML scalar/sequence parsing, including quoting,
  // remains with librime. Verify coverage against the parsed map.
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
  if (!RIME_PROVIDED(api, config_begin_map) ||
      !RIME_PROVIDED(api, config_next) || !RIME_PROVIDED(api, config_end) ||
      !RIME_PROVIDED(api, config_list_size) ||
      !RIME_PROVIDED(api, config_get_cstring) || !parsed.Load(yaml))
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
    for (size_t i = 0; i < count; ++i) {
      const auto member = path + "/@" + std::to_string(i);
      const char* value = api->config_get_cstring(&parsed.config, member.c_str());
      if (!value) return false;
      std::wstring text = DecodeUtf8(value);
      if (text.empty() || text.size() > kMaxItemUnits) return false;
      entry->second.push_back(std::move(text));
    }
  }
  if (!rewrites || symbols.size() != rewrites) return false;

  // Aliases are intentionally small and auditable. Their values must exist in
  // the named upstream category; no independent symbol table is shipped.
  struct Alias { const char* name; const char* category; const wchar_t* value; };
  constexpr Alias kAliases[] = {{"dunhao", "bd", L"、"}, {"jifen", "sx", L"∫"}};
  for (const auto& alias : kAliases) {
    const auto category = symbols.find(alias.category);
    if (category == symbols.end()) return false;
    const auto& members = category->second;
    const auto value = std::find(members.begin(), members.end(), alias.value);
    if (value == members.end() || !symbols.emplace(alias.name,
        std::vector<std::wstring>{*value}).second) return false;
  }
  *index = std::move(symbols);
  return true;
}

bool OfflineLookupCache::Lookup(const std::string& shared_data_dir, RimeApi* api,
                                LookupKind kind, const std::string& code,
                                uint32_t page, std::vector<std::wstring>* items,
                                bool* more) {
  items->clear();
  *more = false;
  if (!api || !IsOfflineLookupCode(kind, code)) return false;
  auto& index = kind == LookupKind::kStroke ? stroke_ : symbols_;
  if (index.empty()) {
    const std::wstring dir = DecodeUtf8(shared_data_dir);
    if (dir.empty() || !(kind == LookupKind::kStroke ? LoadStroke(dir, api, &index)
                                                    : LoadSymbols(dir, api, &index)))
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

}  // namespace autoime
