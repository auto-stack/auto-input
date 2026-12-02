// PLAN-019: read-only lookup in the owner's installed Rime resources.
#ifndef AUTOIME_OFFLINE_LOOKUP_H_
#define AUTOIME_OFFLINE_LOOKUP_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../probe/rime_api.h"

namespace autoime {

enum class LookupKind : uint8_t { kStroke = 1, kSymbol = 2 };
inline constexpr uint32_t kOfflineLookupPageSize = 5;
inline constexpr size_t kOfflineLookupMaxCodeLength = 64;

// Empty queries check availability without returning candidates. Symbol codes
// omit the slash and retain case (/a and /A are distinct official categories).
inline bool IsOfflineLookupCode(LookupKind kind, std::string_view code) {
  if (code.size() > kOfflineLookupMaxCodeLength) return false;
  switch (kind) {
    case LookupKind::kStroke:
      return code.find_first_not_of("hspnz") == std::string_view::npos;
    case LookupKind::kSymbol:
      return code.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                    "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") ==
             std::string_view::npos;
  }
  return false;
}

// Used on the owner's serialized path only. Each source is loaded lazily and
// independently; only complete successful indexes are cached. No Rime session,
// user directory or writable config is consulted.
class OfflineLookupCache {
 public:
  bool Lookup(const std::string& shared_data_dir, RimeApi* api, LookupKind kind,
              const std::string& code, uint32_t page,
              std::vector<std::wstring>* items, bool* more);

 private:
  using Index = std::unordered_map<std::string, std::vector<std::wstring>>;
  static bool LoadStroke(const std::wstring& dir, RimeApi* api, Index* index);
  static bool LoadSymbols(const std::wstring& dir, RimeApi* api, Index* index);

  Index stroke_;
  Index symbols_;
};

}  // namespace autoime

#endif  // AUTOIME_OFFLINE_LOOKUP_H_
