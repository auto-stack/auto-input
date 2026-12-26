// PLAN-019: read-only lookup in the owner's installed Rime resources (extracted to core/ in PLAN-021).
#ifndef AUTOIME_CORE_OFFLINE_LOOKUP_H_
#define AUTOIME_CORE_OFFLINE_LOOKUP_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include "../windows/probe/rime_api.h"
#else
#include <rime_api.h>
#endif

namespace autoime {

// Wire value 1 is reserved for the unshipped stroke prototype. Do not reuse it.
enum class LookupKind : uint8_t { kSymbol = 2, kStroke = 3 };
inline constexpr uint32_t kOfflineLookupPageSize = 5;
inline constexpr size_t kOfflineLookupMaxCodeLength = 64;

inline bool IsOfflineLookupCode(LookupKind kind, std::string_view code) {
  if (kind == LookupKind::kStroke)
    return code.size() <= kOfflineLookupMaxCodeLength &&
           code.find_first_not_of("hspnz") == std::string_view::npos;
  return kind == LookupKind::kSymbol && code.size() <= kOfflineLookupMaxCodeLength &&
         code.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") ==
             std::string_view::npos;
}

class OfflineLookupCache {
 public:
  bool LookupUtf8(const std::string& shared_data_dir, RimeApi* api,
                  LookupKind kind, const std::string& code, uint32_t page,
                  std::vector<std::string>* items, bool* more);

#ifdef _WIN32
  bool Lookup(const std::string& shared_data_dir, RimeApi* api, LookupKind kind,
              const std::string& code, uint32_t page,
              std::vector<std::wstring>* items, bool* more);
#endif

 private:
  using Index = std::unordered_map<std::string, std::vector<std::string>>;
  static bool LoadSymbols(const std::string& dir_utf8, RimeApi* api, Index* index);

  static bool LoadStroke(const std::string& dir_utf8, RimeApi* api, Index* index);
  Index stroke_;
  Index symbols_;
};

}  // namespace autoime

#endif  // AUTOIME_CORE_OFFLINE_LOOKUP_H_
