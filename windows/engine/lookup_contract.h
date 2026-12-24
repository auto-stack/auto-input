// PLAN-028 T-01 consumer-side quick-lookup.fpack/1 draft contract validator and
// stale-response/focus policy. Pure C++17, no network/transport or TSF state.
// Controlled-response contract tests only: real delivery waits for delivered
// AutoLookup PLAN-001 and AutoOS PLAN-087 interfaces (Plan 028 §10).
#ifndef AUTOIME_ENGINE_LOOKUP_CONTRACT_H_
#define AUTOIME_ENGINE_LOOKUP_CONTRACT_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace autoime {

constexpr size_t kMaxLookupUtf8Bytes = 512;
constexpr size_t kMaxLookupResults = 10;
constexpr const char* kLookupInterfaceVersion = "quick-lookup.fpack/1";

enum class LookupStatus {
  kOk = 0,           // allowed locally, or validated hit result
  kNotFound,         // distinct from every error
  kEmptyInput,
  kEmptySelection,
  kTooLarge,
  kUnknownSource,
  kInvalidRequest,
  kInvalidRequestId,
  kVersionMismatch,
  kUnauthorized,
  kSourceUnavailable,
  kTimeout,
  kInvalidResponse,
  kRestrictedTarget,
};

struct LookupRequest {
  std::string version = kLookupInterfaceVersion;
  std::string request_id;
  std::string source;
  std::string text_utf8;
};

struct LookupItem {
  std::string entry_id;
  std::string category;
  std::string headword;
  std::string gloss;
  std::string source_id;
  std::string resource_id;
  std::string resource_version;
  std::string locator;
};

struct LookupResult {
  LookupStatus status = LookupStatus::kInvalidResponse;
  std::vector<LookupItem> items;
};

// Local request validation against negotiated/initially allowed source IDs.
LookupStatus ValidateLookupRequest(const LookupRequest& req,
                                   const std::vector<std::string>& allowed_sources);

// Direct selection shortcut gate: restricted target wins over size checks;
// empty selection never sends a body. Returns kOk when permitted.
LookupStatus EvaluateDirectSelection(const std::wstring& selection_utf16,
                                     bool restricted_target);

// Parse and validate lookup response JSON body. Non-hit/error outcomes always
// return empty items. Enforces version, correlation ID, <=10 items and complete
// citation provenance (source_id, resource_id, resource_version, locator).
LookupResult ParseLookupResponse(const std::string& json_body,
                                 const std::string& expected_request_id);

std::string BuildLookupRequestJson(const LookupRequest& req);

// Sequence/session/request/source/focus-generation bound response gate.
class LookupRequestGate {
 public:
  void Begin(uint64_t session, const std::string& request_id,
             const std::string& source, uint64_t focus_generation);
  void Close();
  void SetFocusGeneration(uint64_t focus_generation);
  bool ShouldApply(uint64_t session, const std::string& request_id,
                   const std::string& source, uint64_t focus_generation);

 private:
  bool active_ = false;
  bool consumed_ = false;
  uint64_t session_ = 0;
  std::string request_id_;
  std::string source_;
  uint64_t query_generation_ = 0;
  uint64_t focus_generation_ = 0;
};

// Focus return on close: only return to original editor when it is still valid,
// the lookup panel currently owns foreground, and the user did not switch away.
bool ShouldReturnLookupFocus(bool original_target_valid,
                             bool lookup_owns_foreground,
                             bool user_switched_elsewhere);

const wchar_t* LookupStatusMessage(LookupStatus status);

// Candidate selection chord predicate (proposal: Ctrl+Shift+L, no Alt/Win so
// AltGr never triggers; repeat never triggers; F1-F5 chords never match).
bool IsLookupShortcutChord(unsigned vk, bool ctrl, bool shift, bool alt, bool win,
                           bool repeat);

}  // namespace autoime

#endif  // AUTOIME_ENGINE_LOOKUP_CONTRACT_H_
