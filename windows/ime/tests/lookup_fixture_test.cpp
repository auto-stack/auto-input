// PLAN-028 T-01 native fixture cases: lookup_selection, lookup_contract,
// lookup_stale. Controlled responses and pure consumer contract boundary logic
// only — NOT real upstream service delivery (AutoLookup 001 and AutoOS 087 are
// still drafting; Plan 028 §10 forbids test-double real-delivery claims).
#include "../../engine/lookup_contract.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include <windows.h>

namespace {

struct LChecker {
  int* checks = nullptr;
  int failures = 0;
  void Check(bool ok, const char* label) {
    if (checks) ++(*checks);
    if (!ok) {
      ++failures;
      std::printf("FAIL [%s]\n", label);
    }
  }
};

std::string FixturePath() {
#ifdef AUTOIME_LOOKUP_FIXTURE_PATH
  return AUTOIME_LOOKUP_FIXTURE_PATH;
#else
  std::string path = __FILE__;
  std::replace(path.begin(), path.end(), '/', char(92));
  const std::string marker = std::string("windows") + char(92) + "ime" + char(92) + "tests" + char(92);
  const size_t pos = path.rfind(marker);
  if (pos == std::string::npos || pos == 0) return "shared\\tests\\quick-lookup-contract.json";
  return path.substr(0, pos) + "shared\\tests\\quick-lookup-contract.json";
#endif
}

std::string ReadSmallFile(const std::string& path) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return std::string();
  fseek(f, 0, SEEK_END);
  const long sz = ftell(f);
  if (sz <= 0 || sz > 4 * 1024 * 1024) { fclose(f); return std::string(); }
  fseek(f, 0, SEEK_SET);
  std::string out(static_cast<size_t>(sz), '\0');
  const size_t got = fread(out.data(), 1, out.size(), f);
  fclose(f);
  out.resize(got);
  return out;
}

std::string ItemJson(int i, bool omit_version, bool omit_locator) {
  std::string s = "{\"entry_id\":\"en:e" + std::to_string(i) +
                  "\",\"category\":\"en-zh-entry\",\"headword\":\"record\",\"gloss\":\"释义\",\"source\":{\"source_id\":\"en-zh\",\"resource_id\":\"ecdict\"";
  if (!omit_version) s += ",\"resource_version\":\"v1\"";
  if (!omit_locator) s += ",\"locator\":\"lemma:record\"";
  s += "}}";
  return s;
}

std::string ResponseJson(const std::string& rid, const std::string& status,
                         const std::vector<std::string>& items,
                         const std::string& ver = autoime::kLookupInterfaceVersion) {
  std::string s = "{\"version\":\"" + ver + "\",\"request_id\":\"" + rid +
                  "\",\"status\":\"" + status + "\",\"items\":[";
  for (size_t i = 0; i < items.size(); ++i) {
    if (i) s += ",";
    s += items[i];
  }
  s += "]}";
  return s;
}

}  // namespace

int TestLookupSelectionFixture(int* checks) {
  LChecker c{checks, 0};
  using autoime::LookupStatus;

  // Trigger predicate: Ctrl+Shift+L only, AltGr/repeat/F1-F5 never collide.
  c.Check(autoime::IsLookupShortcutChord(0x4C, true, true, false, false, false),
          "Ctrl+Shift+L matches proposed lookup chord");
  for (unsigned vk : {0x70u, 0x71u, 0x72u, 0x73u, 0x74u, 0x75u}) {
    c.Check(!autoime::IsLookupShortcutChord(vk, true, true, false, false, false),
            "F1-F5 keys never match lookup selection chord");
  }
  c.Check(!autoime::IsLookupShortcutChord(0x4C, true, true, true, false, false),
          "AltGr (Ctrl+Alt) never triggers selection lookup");
  c.Check(!autoime::IsLookupShortcutChord(0x4C, true, true, false, false, true),
          "auto-repeat never triggers selection lookup");
  c.Check(!autoime::IsLookupShortcutChord(0x4C, true, false, false, false, false),
          "Ctrl+L alone stays with existing AI/history behavior");

  const std::string fjson = ReadSmallFile(FixturePath());
  c.Check(fjson.find("selection_cases") != std::string::npos &&
              fjson.find("over_10_rejected") != std::string::npos,
          "committed boundary selection fixture file present");

  const std::wstring s512(512, L'a');
  const std::wstring s513(513, L'a');
  c.Check(autoime::EvaluateDirectSelection(L"", false) == LookupStatus::kEmptySelection,
          "empty selection direct shortcut rejected locally with zero request");
  c.Check(autoime::EvaluateDirectSelection(s512, false) == LookupStatus::kOk,
          "512-character ASCII selection at boundary passes local gate");
  c.Check(autoime::EvaluateDirectSelection(s513, false) == LookupStatus::kTooLarge,
          "513-byte selection over UTF-8 limit rejected locally");
  // U+20BB7 surrogate pair (D842 DFB7) + variation selector FE0E = 7 UTF-8 bytes.
  const std::wstring nonbmp = {static_cast<wchar_t>(0xD842), static_cast<wchar_t>(0xDFB7),
                               static_cast<wchar_t>(0xFE0E)};
  c.Check(autoime::EvaluateDirectSelection(nonbmp, false) == LookupStatus::kOk,
          "supplementary-plane rare character with VS preserved passes gate");
  c.Check(autoime::EvaluateDirectSelection(s513, true) == LookupStatus::kRestrictedTarget &&
              autoime::EvaluateDirectSelection(L"pw", true) == LookupStatus::kRestrictedTarget,
          "restricted/password/PIN/readonly/disabled target wins over size and never sends");

  const std::vector<std::string> sources = {"en-zh", "zh-reference"};
  autoime::LookupRequest rq;
  rq.request_id = "sel-1";
  rq.source = "en-zh";
  rq.text_utf8 = std::string(512, 'a');
  c.Check(autoime::ValidateLookupRequest(rq, sources) == LookupStatus::kOk,
          "512 UTF-8 byte request accepted at exact limit");
  rq.text_utf8 = std::string(513, 'a');
  c.Check(autoime::ValidateLookupRequest(rq, sources) == LookupStatus::kTooLarge,
          "513 UTF-8 byte request rejected before transport");
  rq.text_utf8 = "   ";
  c.Check(autoime::ValidateLookupRequest(rq, sources) == LookupStatus::kEmptyInput,
          "whitespace-only selection query rejected as empty input");
  rq.text_utf8 = "record";
  rq.version = "quick-lookup.fpack/2";
  c.Check(autoime::ValidateLookupRequest(rq, sources) == LookupStatus::kVersionMismatch,
          "request interface version mismatch rejected locally");
  rq.version = autoime::kLookupInterfaceVersion;
  rq.source = "web-search";
  c.Check(autoime::ValidateLookupRequest(rq, sources) == LookupStatus::kUnknownSource,
          "unnegotiated source rejected locally without request");
  rq.source = "en-zh";
  rq.request_id.clear();
  c.Check(autoime::ValidateLookupRequest(rq, sources) == LookupStatus::kInvalidRequestId,
          "missing correlation request id rejected locally");
  return c.failures;
}

int TestLookupContractFixture(int* checks) {
  LChecker c{checks, 0};
  using autoime::LookupStatus;

  std::vector<std::string> one = {ItemJson(0, false, false)};
  auto r1 = autoime::ParseLookupResponse(
      ResponseJson("q1", "ok", one), "q1");
  c.Check(r1.status == LookupStatus::kOk && r1.items.size() == 1 &&
              r1.items[0].resource_version == "v1" &&
              r1.items[0].locator == "lemma:record",
          "well-cited hit response parsed with entry and provenance");

  std::vector<std::string> ten;
  for (int i = 0; i < 10; ++i) ten.push_back(ItemJson(i, false, false));
  c.Check(autoime::ParseLookupResponse(ResponseJson("q1", "ok", ten), "q1").status == LookupStatus::kOk,
          "exactly 10 results accepted");
  std::vector<std::string> eleven = ten;
  eleven.push_back(ItemJson(10, false, false));
  c.Check(autoime::ParseLookupResponse(ResponseJson("q1", "ok", eleven), "q1").items.empty() &&
              autoime::ParseLookupResponse(ResponseJson("q1", "ok", eleven), "q1").status == LookupStatus::kInvalidResponse,
          "more than 10 results rejected as invalid response with empty items");

  c.Check(autoime::ParseLookupResponse(ResponseJson("q1", "not_found", {}), "q1").status == LookupStatus::kNotFound &&
              autoime::ParseLookupResponse(ResponseJson("q1", "ok", {}), "q1").status == LookupStatus::kNotFound,
          "not_found distinct from hit and from errors across both upstream prose variants");
  c.Check(autoime::ParseLookupResponse(ResponseJson("q1", "unauthorized", {}), "q1").status == LookupStatus::kUnauthorized &&
              autoime::ParseLookupResponse(ResponseJson("q1", "source_unavailable", {}), "q1").status == LookupStatus::kSourceUnavailable &&
              autoime::ParseLookupResponse(ResponseJson("q1", "timeout", {}), "q1").status == LookupStatus::kTimeout &&
              autoime::ParseLookupResponse(ResponseJson("q1", "invalid_input", {}), "q1").status == LookupStatus::kInvalidRequest,
          "unauthorized, source unavailable, timeout and invalid input have distinct statuses");

  auto wrong_id = autoime::ParseLookupResponse(ResponseJson("q-old", "ok", one), "q1");
  c.Check(wrong_id.status == LookupStatus::kInvalidResponse && wrong_id.items.empty(),
          "mismatched correlation request_id rejected with zero items");
  auto wrong_ver = autoime::ParseLookupResponse(
      ResponseJson("q1", "ok", one, "quick-lookup.fpack/9"), "q1");
  c.Check(wrong_ver.status == LookupStatus::kVersionMismatch && wrong_ver.items.empty(),
          "response interface version mismatch rejected distinctly");

  std::vector<std::string> no_ver = {ItemJson(0, true, false)};
  std::vector<std::string> no_loc = {ItemJson(0, false, true)};
  c.Check(autoime::ParseLookupResponse(ResponseJson("q1", "ok", no_ver), "q1").status == LookupStatus::kInvalidResponse &&
              autoime::ParseLookupResponse(ResponseJson("q1", "ok", no_loc), "q1").status == LookupStatus::kInvalidResponse,
          "missing resource version or locator citation rejected and never shown as sourced");
  c.Check(autoime::ParseLookupResponse("{broken", "q1").status == LookupStatus::kInvalidResponse &&
              autoime::ParseLookupResponse("", "q1").items.empty(),
          "malformed or empty response JSON rejected cleanly");

  autoime::LookupRequest req;
  req.request_id = "q-json";
  req.source = "en-zh";
  req.text_utf8 = "record \"quote\"";
  const std::string j = autoime::BuildLookupRequestJson(req);
  c.Check(j.find("\"request_id\":\"q-json\"") != std::string::npos &&
              j.find("record \\\"quote\\\"") != std::string::npos &&
              j.find("audio") == std::string::npos,
          "canonical request JSON carries single text field with escaping and no media fields");
  return c.failures;
}

int TestLookupStaleFixture(int* checks) {
  LChecker c{checks, 0};
  autoime::LookupRequestGate g1;
  g1.Begin(7, "q1", "en-zh", 3);
  c.Check(g1.ShouldApply(7, "q1", "en-zh", 3), "current request response applies once");
  c.Check(!g1.ShouldApply(7, "q1", "en-zh", 3), "duplicate response for same request dropped");

  autoime::LookupRequestGate g2;
  g2.Begin(7, "q1", "en-zh", 3);
  g2.Begin(7, "q2", "en-zh", 3);
  c.Check(!g2.ShouldApply(7, "q1", "en-zh", 3) && g2.ShouldApply(7, "q2", "en-zh", 3),
          "late response from superseded query cannot apply after new query");

  autoime::LookupRequestGate g3;
  g3.Begin(7, "q1", "en-zh", 3);
  g3.Close();
  c.Check(!g3.ShouldApply(7, "q1", "en-zh", 3),
          "response after lookup closed is discarded");

  autoime::LookupRequestGate g4;
  g4.Begin(7, "q1", "en-zh", 3);
  g4.Begin(7, "q3", "zh-reference", 3);
  c.Check(!g4.ShouldApply(7, "q1", "en-zh", 3) &&
              !g4.ShouldApply(7, "q3", "en-zh", 3) &&
              g4.ShouldApply(7, "q3", "zh-reference", 3),
          "source switch rejects responses bound to previous source");

  autoime::LookupRequestGate g5;
  g5.Begin(7, "q1", "en-zh", 3);
  g5.SetFocusGeneration(4);
  c.Check(!g5.ShouldApply(7, "q1", "en-zh", 4) &&
              !g5.ShouldApply(7, "q1", "en-zh", 3),
          "focus generation change invalidates pending query responses in either gen label");

  autoime::LookupRequestGate g6;
  g6.Begin(7, "q1", "en-zh", 3);
  c.Check(!g6.ShouldApply(8, "q1", "en-zh", 3),
          "different session id response never applies");

  c.Check(autoime::ShouldReturnLookupFocus(true, true, false) &&
              !autoime::ShouldReturnLookupFocus(true, false, true) &&
              !autoime::ShouldReturnLookupFocus(false, true, false),
          "focus returned only when original valid and user did not switch elsewhere");
  return c.failures;
}
