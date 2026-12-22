// AutoIME Windows x64 - T-01 engine probe (PLAN-069).
//
// Loads the Weasel-bundled x64 rime.dll, deploys the pinyin schema into a
// fresh EMPTY user directory, and re-verifies the PLAN-069 baseline:
//   t1  typing "nihao" composes "ni hao"; selecting candidate #1 commits
//       exactly one commit whose text is "你好"; the composition then clears.
//   t2  typing "ni" then Esc cancels the composition and commits nothing.
//   t3  two engine sessions keep composition and candidates isolated.
//
// Diagnosable failure modes (per T-01 completion conditions):
//   exit 2  rime.dll missing / not loadable (searched locations printed)
//   exit 3  schema file missing from the shared data dir (path printed)
//   exit 4  deployment failed or expected schema not current
//   exit 5  one of the behavioral tests failed (details printed)
//   exit 0  all tests passed
//
// Usage:
//   rime_probe.exe [--rime-dll PATH] [--shared-data-dir DIR]
//                  [--user-data-dir DIR] [--schema SCHEMA_ID]
//                  [--resources-dir DIR] [--cases FILE] [--keep]
// Defaults resolve WeaselRoot from the registry (HKLM\...\Rime\Weasel) and
// create a fresh empty user dir under %TEMP% (kept when --keep is given;
// a probe-provided dir is removed at exit unless --keep).
//
// PLAN-071 T-01: --cases replays the platform-agnostic candidate expectations
// from shared/tests/cases.json BEFORE the built-in suite, so every rank is
// measured on the same blank user data. Case replay is read-only (compose +
// read candidates, no selection, no commit); the built-in t1..t10 suite then
// runs unchanged after it.
//
// PLAN-073 T-01: a case may add "scan": true to scan the WHOLE candidate list
// (librime candidate_list_* API) and record its 1-based rank in the trace and
// RESULT detail ("whole-list=N/total", N=0 means not recalled at all). The
// optional "expect_rank_all" asserts that whole-list rank and "target" names
// the text to look for, so 4-syllable abbreviation observations are comparable
// before and after a fix without pretending they are already top-5.
// "expect_none": true is the V-02 negative control: keys with no dictionary hit
// must produce no candidates and no commit.
//
// PLAN-078 T-01: "expect_absent" (one text, or a JSON array of texts) is the
// negative expectation for candidate admission: the named texts must NOT be
// reachable for the keys. With "scan": true the whole candidate list is
// checked (V-01 "SQLite 全表缺席"); without scan only page 0 is. Case keys may
// contain uppercase letters; every uppercase letter is replayed the way the
// production KeyRouter does it (uppercase keysym + Shift mask), so the replay
// covers the real key path rather than a lowercase stand-in.

#include "json_mini.h"
#include "rime_api.h"
#include "segment_cases.h"
#include "quality_cases.h"
#include "../ime/deployment.h"

#include <windows.h>

#include <crtdbg.h>

#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr int kKeysymEscape = 0xff1b;

struct Options {
  std::string rime_dll;
  std::string shared_data_dir;
  std::string user_data_dir;
  std::string schema = "luna_pinyin_simp";
  std::string resources_dir;  // PLAN-070 T-03 schema/dict resources
  std::string cases_path;     // PLAN-071 T-01 shared candidate cases
  std::string segment_cases;
  std::string segment_case;
  std::string quality_cases;
  std::string quality_case;
  std::string quality_phase;
  bool keep_user_dir = false;
  bool user_dir_from_temp = true;  // default user dir is probe-provided
  // PLAN-003 review F5/F13: replay only the shared cases (skip the built-in
  // behavioural suite) on a profile another process prepared and compiled.
  bool cases_only = false;
  bool require_prepared = false;
};

// ---------------------------------------------------------------- utilities

std::string JoinPath(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (!b.empty() && (b[0] == '\\' || b[0] == '/')) return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
  return a + "\\" + b;
}

bool FileExists(const std::string& p) {
  DWORD attrs = GetFileAttributesA(p.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool ReadWeaselRootFromRegistry(std::string* out) {
  char buf[MAX_PATH]{};
  DWORD size = sizeof(buf);
  LSTATUS st = RegGetValueA(HKEY_LOCAL_MACHINE,
                            "SOFTWARE\\WOW6432Node\\Rime\\Weasel",
                            "WeaselRoot", RRF_RT_REG_SZ, nullptr, buf, &size);
  if (st != ERROR_SUCCESS) {
    size = sizeof(buf);
    st = RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Rime\\Weasel",
                      "WeaselRoot", RRF_RT_REG_SZ, nullptr, buf, &size);
  }
  if (st != ERROR_SUCCESS || buf[0] == '\0') return false;
  *out = buf;
  return true;
}

std::string DllFileVersion(const std::string& path) {
  DWORD handle = 0;
  DWORD size = GetFileVersionInfoSizeA(path.c_str(), &handle);
  if (size == 0) return "n/a";
  std::vector<char> data(size);
  if (!GetFileVersionInfoA(path.c_str(), handle, size, data.data()))
    return "n/a";
  VS_FIXEDFILEINFO* info = nullptr;
  UINT len = 0;
  if (!VerQueryValueA(data.data(), "\\", reinterpret_cast<LPVOID*>(&info),
                      &len) || info == nullptr)
    return "n/a";
  char out[64];
  std::snprintf(out, sizeof(out), "%u.%u.%u.%u",
                HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
  return out;
}

bool RemoveTreeRecursively(const std::string& dir) {
  std::string pattern = JoinPath(dir, "*");
  WIN32_FIND_DATAA fd{};
  HANDLE find = FindFirstFileA(pattern.c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return false;
  do {
    const std::string name = fd.cFileName;
    if (name == "." || name == "..") continue;
    const std::string full = JoinPath(dir, name);
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
      RemoveTreeRecursively(full);
    else
      DeleteFileA(full.c_str());
  } while (FindNextFileA(find, &fd));
  FindClose(find);
  return RemoveDirectoryA(dir.c_str()) != 0;
}

std::string JsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += c;
        }
    }
  }
  return out;
}

// Copy one AutoIME resource file into the user dir. `keep_existing` protects
// user-editable files (custom_phrase.txt) from being overwritten.
bool CopyResourceFile(const std::string& dir, const std::string& name,
                      const std::string& user_dir, bool keep_existing) {
  const std::string dst = JoinPath(user_dir, name);
  if (keep_existing && FileExists(dst)) return true;
  return CopyFileA(JoinPath(dir, name).c_str(), dst.c_str(), FALSE) != 0;
}

// Copies the PLAN-070 T-03 schema resources; returns the count or -1.
int CopyAutoIMEResources(const std::string& dir, const std::string& user_dir,
                         std::string* error) {
  if (!CreateDirectoryA(JoinPath(user_dir, "lua").c_str(), nullptr) &&
      GetLastError() != ERROR_ALREADY_EXISTS) {
    if (error) *error = "cannot create lua directory";
    return -1;
  }
  const char* required[] = {"lua\\autoime_segment.lua",
                            "autoime_pinyin.schema.yaml",
                            "autoime_terms.schema.yaml",
                            "autoime_en.schema.yaml",
                            "autoime_words.schema.yaml",
                            "autoime_user_terms.schema.yaml",
                            // PLAN-003: personal Chinese lexicon dependency.
                            "autoime_personal.schema.yaml",
                            "autoime_terms.dict.yaml",
                            "autoime_en.dict.yaml",
                            "autoime_words.dict.yaml"};
  int copied = 0;
  for (const char* name : required) {
    if (!CopyResourceFile(dir, name, user_dir, false)) {
      if (error) *error = std::string("cannot copy ") + name;
      return -1;
    }
    ++copied;
  }
  if (!CopyResourceFile(dir, "custom_phrase.txt", user_dir, true)) {
    if (error) *error = "cannot copy custom_phrase.txt";
    return -1;
  }
  // PLAN-078 T-05: the personal term table is user-owned; seed the shipped
  // template only when the caller did not provide one (run-t05.ps1 seeds it).
  if (!CopyResourceFile(dir, "autoime_user_terms.dict.yaml", user_dir, true)) {
    if (error) *error = "cannot copy autoime_user_terms.dict.yaml";
    return -1;
  }
  // PLAN-003: the personal Chinese word table is user-owned too; the shipped
  // template is only a seed (a caller that pre-seeded entries keeps them).
  if (!CopyResourceFile(dir, "autoime_personal.dict.yaml", user_dir, true)) {
    if (error) *error = "cannot copy autoime_personal.dict.yaml";
    return -1;
  }
  return copied + 3;
}

// Writes `text` only when the file does not already hold exactly it.
bool WriteTextIfChanged(const std::string& path, const std::string& text) {
  std::string existing;
  FILE* in = std::fopen(path.c_str(), "rb");
  if (in) {
    char buffer[4096];
    size_t n = 0;
    while ((n = std::fread(buffer, 1, sizeof(buffer), in)) > 0)
      existing.append(buffer, n);
    std::fclose(in);
  }
  if (existing == text) return true;
  FILE* out = std::fopen(path.c_str(), "wb");
  if (!out) return false;
  const bool ok = std::fwrite(text.data(), 1, text.size(), out) == text.size();
  std::fclose(out);
  return ok;
}

// ------------------------------------------------------------------ tracing

#define TRACE(...)                    \
  do {                                \
    std::printf("[trace] ");          \
    std::printf(__VA_ARGS__);         \
    std::printf("\n");                \
    std::fflush(stdout);              \
  } while (0)

void ProbeNotificationHandler(void*, RimeSessionId, const char* type,
                              const char* value) {
  TRACE("notify type=%s value=%s", type ? type : "(null)",
        value ? value : "(null)");
}

// ------------------------------------------------------------- rime wrapper

struct Rime {
  RimeApi* api = nullptr;

  bool Load(const std::string& dll_path, std::string* error) {
    HMODULE module = LoadLibraryA(dll_path.c_str());
    if (!module) {
      char msg[256];
      std::snprintf(msg, sizeof(msg),
                    "LoadLibraryA failed, GetLastError=%lu", GetLastError());
      *error = msg;
      return false;
    }
    // A x64 process can only load x64 DLLs: surviving LoadLibrary proves the
    // DLL is x64 (this probe is built x64).
    using GetApiFn = RimeApi* (*)(void);
    auto get_api = reinterpret_cast<GetApiFn>(GetProcAddress(
        module, "rime_get_api"));
    if (!get_api) {
      *error = "export rime_get_api not found (not a librime 1.x DLL)";
      return false;
    }
    api = get_api();
    if (!api) {
      *error = "rime_get_api returned NULL";
      return false;
    }
    if (!RIME_PROVIDED(api, setup) || !RIME_PROVIDED(api, initialize) ||
        !RIME_PROVIDED(api, start_maintenance) ||
        !RIME_PROVIDED(api, join_maintenance_thread) ||
        !RIME_PROVIDED(api, create_session) ||
        !RIME_PROVIDED(api, destroy_session) ||
        !RIME_PROVIDED(api, process_key) ||
        !RIME_PROVIDED(api, clear_composition) ||
        !RIME_PROVIDED(api, get_commit) || !RIME_PROVIDED(api, free_commit) ||
        !RIME_PROVIDED(api, get_context) ||
        !RIME_PROVIDED(api, free_context) ||
        !RIME_PROVIDED(api, get_status) || !RIME_PROVIDED(api, free_status) ||
        !RIME_PROVIDED(api, finalize)) {
      *error = "RimeApi struct lacks required members (librime too old)";
      return false;
    }
    return true;
  }

  bool TypeKey(RimeSessionId session, int keysym, const char* label,
               int modifiers = 0) {
    const Bool consumed = api->process_key(session, keysym, modifiers);
    TRACE("process_key session=%zu key=%s(0x%x) mods=0x%x -> consumed=%d",
          static_cast<size_t>(session), label, keysym, modifiers, consumed);
    return consumed != 0;
  }

  // Replays one character exactly like the production key path: an uppercase
  // letter keeps its uppercase keysym and adds the Shift mask (see
  // KeyRouter/KeysymForVk + RimeModifierMask), so explicit-case admission is
  // observed rather than a lowercase code the host never sends.
  bool TypeString(RimeSessionId session, const char* keys) {
    for (const char* p = keys; *p; ++p) {
      const bool upper = *p >= 'A' && *p <= 'Z';
      char label[2] = {*p, 0};
      if (!TypeKey(session, static_cast<int>(*p), label, upper ? 1 : 0))
        return false;
    }
    return true;
  }

  bool GetPreedit(RimeSessionId session, std::string* out) {
    RIME_STRUCT(RimeContext, ctx);
    if (!api->get_context(session, &ctx)) return false;
    if (ctx.composition.preedit) *out = ctx.composition.preedit;
    api->free_context(&ctx);
    return true;
  }

  bool GetFirstCandidate(RimeSessionId session, std::string* out) {
    RIME_STRUCT(RimeContext, ctx);
    if (!api->get_context(session, &ctx)) return false;
    if (ctx.menu.num_candidates > 0 && ctx.menu.candidates &&
        ctx.menu.candidates[0].text)
      *out = ctx.menu.candidates[0].text;
    api->free_context(&ctx);
    return true;
  }

  bool GetStatusSchema(RimeSessionId session, std::string* schema_id,
                       std::string* schema_name) {
    RIME_STRUCT(RimeStatus, status);
    if (!api->get_status(session, &status)) return false;
    if (status.schema_id) *schema_id = status.schema_id;
    if (status.schema_name) *schema_name = status.schema_name;
    api->free_status(&status);
    return true;
  }

  // Returns the pending commit text; *has_commit reports whether there was
  // an unread commit at all.
  std::string TakeCommit(RimeSessionId session, bool* has_commit) {
    RIME_STRUCT(RimeCommit, commit);
    std::string text;
    *has_commit = api->get_commit(session, &commit) != 0;
    if (*has_commit) {
      if (commit.text) text = commit.text;
      api->free_commit(&commit);
    }
    return text;
  }

  // One candidate page plus the schema's real selection labels (PLAN-070
  // T-03: snapshots must carry labels, page index and page version data).
  struct Page {
    std::string preedit;
    int page_size = 0;
    int page_no = 0;
    int highlighted = 0;
    bool is_last_page = true;
    std::vector<std::string> texts;
    std::vector<std::string> comments;
    std::vector<std::string> labels;
    std::string select_keys;
  };

  bool GetPage(RimeSessionId session, Page* page) {
    page->preedit.clear();
    page->page_no = 0;
    page->page_size = 0;
    page->highlighted = 0;
    page->is_last_page = true;
    page->texts.clear();
    page->comments.clear();
    page->labels.clear();
    page->select_keys.clear();
    RIME_STRUCT(RimeContext, ctx);
    if (!api->get_context(session, &ctx)) return false;
    if (ctx.composition.preedit) page->preedit = ctx.composition.preedit;
    page->page_no = ctx.menu.page_no;
    page->page_size = ctx.menu.page_size;
    page->is_last_page = ctx.menu.is_last_page != 0;
    if (ctx.menu.select_keys) page->select_keys = ctx.menu.select_keys;
    // librime exposes the whole candidate list plus the current page index;
    // the UI must show only this page's slice (PLAN-070 T-03 page index).
    const int total = ctx.menu.num_candidates;
    const int page_size = ctx.menu.page_size > 0 ? ctx.menu.page_size
                                                 : (total > 0 ? total : 1);
    int begin = page->page_no * page_size;
    if (begin >= total) begin = 0;  // defensive: already page-local arrays
    const int end = (begin + page_size < total) ? begin + page_size : total;
    page->highlighted = ctx.menu.highlighted_candidate_index;
    if (page->highlighted >= begin && page->highlighted < end)
      page->highlighted -= begin;
    else if (page->highlighted >= page_size)
      page->highlighted -= begin;
    for (int i = begin; i < end && ctx.menu.candidates; ++i) {
      page->texts.push_back(ctx.menu.candidates[i].text
                                ? ctx.menu.candidates[i].text
                                : "");
      page->comments.push_back(ctx.menu.candidates[i].comment
                                   ? ctx.menu.candidates[i].comment
                                   : "");
      std::string label;
      if (ctx.select_labels && ctx.select_labels[i])
        label = ctx.select_labels[i];
      page->labels.push_back(label);
    }
    // Older librime builds expose only menu.select_keys; derive the display
    // labels from it so the probe checks the same labels the UI shows.
    if (!page->select_keys.empty()) {
      for (size_t i = 0; i < page->labels.size() &&
                         i < page->select_keys.size();
           ++i) {
        if (page->labels[i].empty())
          page->labels[i] = std::string(1, page->select_keys[i]);
      }
    }
    api->free_context(&ctx);
    return true;
  }

  int FindOnPage(const Page& page, const std::string& text) {
    for (size_t i = 0; i < page.texts.size(); ++i)
      if (page.texts[i] == text) return static_cast<int>(i);
    return -1;
  }

  // PLAN-073 T-01: scan the WHOLE candidate list, not only page 0, so a target
  // that is recalled but ranked below the first page is distinguished from one
  // that is not recalled at all. Index is 1-based; 0 means "not recalled".
  bool ScanCandidateList(RimeSessionId session, std::vector<std::string>* texts) {
    texts->clear();
    if (!RIME_PROVIDED(api, candidate_list_begin) ||
        !RIME_PROVIDED(api, candidate_list_next) ||
        !RIME_PROVIDED(api, candidate_list_end))
      return false;
    RimeCandidateListIterator it{};  // this struct has no data_size field
    if (!api->candidate_list_begin(session, &it)) return false;
    // begin() may hand back an empty iterator slot; only real texts count so
    // the whole-list rank is directly comparable with the page-0 rank.
    do {
      if (it.candidate.text) texts->push_back(it.candidate.text);
    } while (api->candidate_list_next(&it));
    api->candidate_list_end(&it);
    return !texts->empty();
  }

  // Selects the candidate shown under `label` (what the user actually presses
  // and sees in the candidate window).
  bool SelectLabel(RimeSessionId session, const std::string& label) {
    if (label.empty()) return false;
    return api->process_key(session,
                            static_cast<int>(static_cast<unsigned char>(
                                label[0])),
                            0) != 0;
  }

  bool SelectIndex(RimeSessionId session, size_t index) {
    if (!RIME_PROVIDED(api, select_candidate)) return false;
    return api->select_candidate(session, index) != 0;
  }

  bool Deploy() {
    if (RIME_PROVIDED(api, deploy)) {
      const Bool ok = api->deploy();
      if (ok) return true;
    }
    api->start_maintenance(True);
    if (api->is_maintenance_mode()) api->join_maintenance_thread();
    return true;
  }

  // A user-edited stabledb phrase file is only re-imported when the engine is
  // restarted (this is what an explicit "redeploy" does in the real IME).
  bool Restart(RimeTraits traits) {
    api->finalize();
    api->setup(&traits);
    api->initialize(&traits);
    api->start_maintenance(False);
    if (api->is_maintenance_mode()) api->join_maintenance_thread();
    return true;
  }
};

long long NowUs() {
  static LARGE_INTEGER freq{};
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return freq.QuadPart ? now.QuadPart * 1000000 / freq.QuadPart : 0;
}

struct TestResult {
  std::string name;
  bool pass;
  std::string detail;
  double ms = 0.0;
};

// Aggregate counts for the shared cases replay (PLAN-071 T-01): preferred
// hit = the case's target text ranked #1 on page 0; top-5 hit = ranked
// within the first page (page size 5).
struct CasesStats {
  size_t total = 0;
  size_t passed = 0;
  size_t preferred_hits = 0;
  size_t top5_hits = 0;
};

bool ReadAllBytes(const std::string& path, std::string* out) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return false;
  char buf[8192];
  size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) out->append(buf, n);
  const bool ok = !std::ferror(f);
  std::fclose(f);
  return ok;
}

// Replays the shared platform-agnostic candidate expectations (PLAN-071
// T-01). One expectation per case selects the TARGET text whose page-0 rank
// is recorded (expect_first / expect_top5 / expect_rank[0]); all given
// expectations must hold for the case to pass. Read-only by contract: the
// composition is typed and read but never selected or committed, so ranks
// are measured on the same blank user data on every platform.
bool RunSharedCases(Rime& rime, RimeSessionId session,
                    const std::string& cases_path,
                    std::vector<TestResult>* results, CasesStats* stats,
                    std::string* error) {
  std::string src;
  if (!ReadAllBytes(cases_path, &src)) {
    *error = "cannot read cases file: " + cases_path;
    return false;
  }
  json_mini::Value root;
  std::string parse_error;
  if (!json_mini::Parse(src, &root, &parse_error)) {
    *error = "cases JSON invalid: " + parse_error;
    return false;
  }
  const json_mini::Value* cases = root.member("cases");
  if (!cases || cases->kind != json_mini::Value::Kind::Array ||
      cases->array.empty()) {
    *error = "cases file has no non-empty \"cases\" array";
    return false;
  }
  for (const json_mini::ValuePtr& cv : cases->array) {
    if (cv->kind != json_mini::Value::Kind::Object) {
      *error = "each case must be an object";
      return false;
    }
    ++stats->total;
    TestResult r;
    r.name = "case-" + cv->str_or("id", "");
    const long long case_start = NowUs();
    const std::string id = cv->str_or("id", "");
    const std::string keys = cv->str_or("keys", "");
    const std::string expect_first = cv->str_or("expect_first", "");
    const std::string expect_top5 = cv->str_or("expect_top5", "");
    std::string rank_text;
    int expected_rank = 0;
    if (const json_mini::Value* er = cv->member("expect_rank")) {
      if (er->kind == json_mini::Value::Kind::Array && er->array.size() == 2 &&
          er->array[0]->kind == json_mini::Value::Kind::String &&
          er->array[1]->kind == json_mini::Value::Kind::Number) {
        rank_text = er->array[0]->string;
        expected_rank = static_cast<int>(er->array[1]->number);
      }
    }
    // PLAN-073 T-01: optional whole-list rank ("scan": true, "expect_rank_all")
    // separates "not recalled" from "recalled below page 0". Page-0 fields keep
    // their PLAN-071 meaning.
    const json_mini::Value* scan_flag = cv->member("scan");
    // rime_api.h #defines Bool to int, so the enum name Kind::Bool is unusable
    // here; json_mini only sets boolean for a JSON true value.
    const bool scan = scan_flag && scan_flag->boolean;
    const json_mini::Value* era = cv->member("expect_rank_all");
    int expected_rank_all = 0;
    if (era && era->kind == json_mini::Value::Kind::Number)
      expected_rank_all = static_cast<int>(era->number);
    // PLAN-073 V-02: a negative control asserts that an input with no
    // dictionary hit produces no candidates and no commit at all.
    const json_mini::Value* none_flag = cv->member("expect_none");
    const bool expect_none = none_flag && none_flag->boolean;
    // PLAN-078 T-01: negative admission expectation (V-01). One text or an
    // array; matching is exact and whole-list when "scan" is requested.
    std::vector<std::string> absent;
    if (const json_mini::Value* ea = cv->member("expect_absent")) {
      if (ea->kind == json_mini::Value::Kind::String) {
        absent.push_back(ea->string);
      } else if (ea->kind == json_mini::Value::Kind::Array) {
        for (const json_mini::ValuePtr& av : ea->array) {
          if (av->kind == json_mini::Value::Kind::String)
            absent.push_back(av->string);
        }
      }
    }
    const std::string explicit_target = cv->str_or("target", "");
    const std::string target = !explicit_target.empty()
                                   ? explicit_target
                                   : (!expect_first.empty()
                                          ? expect_first
                                          : (!expect_top5.empty() ? expect_top5
                                                                  : rank_text));
    std::string detail;
    int rank = 0;
    int rank_all = 0;
    size_t total_all = 0;
    bool ok_case = false;
    bool none_confirmed = false;
    bool absent_confirmed = false;
    if (id.empty()) {
      detail = "case has no id";
    } else if (keys.empty()) {
      detail = "case has no keys";
    } else if (target.empty() && !expect_none && absent.empty()) {
      detail = "case has no expectation (expect_first/expect_top5/expect_rank)";
    } else {
      rime.api->clear_composition(session);
      bool ok = rime.TypeString(session, keys.c_str());
      Rime::Page page;
      ok = ok && rime.GetPage(session, &page);
      for (size_t i = 0; i < page.texts.size() && i < 5; ++i) {
        TRACE("case %s top%zu: '%s'", id.c_str(), i + 1,
              page.texts[i].c_str());
      }
      std::vector<std::string> all_texts;
      bool scanned = false;
      if (ok && scan) {
        scanned = rime.ScanCandidateList(session, &all_texts);
        if (scanned) {
          total_all = all_texts.size();
          for (size_t i = 0; i < all_texts.size(); ++i) {
            if (all_texts[i] == target) {
              rank_all = static_cast<int>(i) + 1;
              break;
            }
          }
          TRACE("case %s allrank=%d total=%zu", id.c_str(), rank_all,
                total_all);
        }
      }
      if (ok) {
        const int idx = rime.FindOnPage(page, target);
        rank = idx >= 0 ? idx + 1 : 0;
      }
      if (!ok) {
        detail = "engine calls failed (keys '" + keys + "')";
      } else if (expect_none && !page.texts.empty()) {
        detail = "expected no candidates but got '" + page.texts[0] + "'";
      } else if (page.texts.empty()) {
        if (expect_none) {
          bool has_commit = false;
          const std::string commit = rime.TakeCommit(session, &has_commit);
          if (has_commit || !commit.empty()) {
            detail = "no candidates but engine committed '" + commit + "'";
          } else {
            none_confirmed = true;
            detail = "no candidates, no commit (as expected)";
          }
        } else if (!absent.empty()) {
          // No candidate at all trivially satisfies the absence expectation
          // (V-01: an uppercase code must not reach the alias table).
          absent_confirmed = true;
        } else {
          detail = "no candidates for keys '" + keys + "'";
        }
      } else if (scan && !scanned) {
        detail = "candidate-list scan unavailable (librime API missing)";
      } else {
        if (!absent.empty()) {
          const std::vector<std::string>& pool =
              (scan && scanned) ? all_texts : page.texts;
          for (const std::string& text : absent) {
            for (const std::string& seen : pool) {
              if (seen == text) {
                detail = "'" + text + "' present but expected absent";
                break;
              }
            }
            if (!detail.empty()) break;
          }
          if (detail.empty()) absent_confirmed = true;
        }
        if (detail.empty() && !expect_first.empty() && rank != 1) {
          detail = "first='" + page.texts[0] + "' expected '" + expect_first +
                   "'";
        }
        if (detail.empty() && !expect_top5.empty() &&
            (rank == 0 || rank > 5)) {
          detail = "'" + expect_top5 + "' not in top-5 (rank=" +
                   std::to_string(rank) + ")";
        }
        if (detail.empty() && !rank_text.empty() && rank != expected_rank) {
          detail = "'" + rank_text + "' rank=" + std::to_string(rank) +
                   " expected " + std::to_string(expected_rank);
        }
        if (detail.empty() && expected_rank_all > 0 &&
            rank_all != expected_rank_all) {
          detail = "'" + target + "' whole-list rank=" +
                   std::to_string(rank_all) + " expected " +
                   std::to_string(expected_rank_all);
        }
        if (!detail.empty())
          detail += " (rank=" + std::to_string(rank) +
                    ", whole-list=" + std::to_string(rank_all) + ")";
      }
      ok_case = detail.empty() || none_confirmed || absent_confirmed;
      // Per-case rank lands in the durable RESULT line (PLAN-071 T-01:
      // record the rank of every case, not only failures; PLAN-073 T-01 adds
      // the whole-list rank so recall gaps and ordering gaps are separable).
      if (ok_case && !none_confirmed) {
        if (rank > 0) detail = "rank=" + std::to_string(rank);
        if (!absent.empty())
          detail += detail.empty() ? "absent-ok" : ", absent-ok";
        if (scan)
          detail += ", whole-list=" + std::to_string(rank_all) + "/" +
                    std::to_string(total_all);
      }
      if (rank == 1) ++stats->preferred_hits;
      if (rank >= 1 && rank <= 5) ++stats->top5_hits;
      rime.api->clear_composition(session);
    }
    r.detail = detail;
    r.pass = ok_case;
    if (r.pass) ++stats->passed;
    r.ms = (NowUs() - case_start) / 1000.0;
    results->push_back(std::move(r));
  }
  return true;
}

int PrintUsageError(const char* msg) {
  std::printf("ERROR bad usage: %s\n", msg);
  std::printf("usage: rime_probe.exe [--rime-dll PATH] [--shared-data-dir DIR]"
              " [--user-data-dir DIR] [--schema SCHEMA_ID]"
              " [--resources-dir DIR] [--cases FILE] [--cases-only]"
              " [--segment-cases FILE] [--segment-case ID]"
              " [--quality-cases FILE --quality-phase rank|commit|train|counts"
              "|boundary|boundary-remote|sentence"
              " [--quality-case ID]]"
              " [--require-prepared] [--keep]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
#ifdef _DEBUG
  // Debug CRT: route assertion/error reports to the debugger and stderr.
  // The default modal MessageBox silently blocks a console tool forever.
  _CrtSetReportMode(_CRT_WARN, _CRTDBG_MODE_DEBUG | _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_WARN, _CRTDBG_FILE_STDERR);
  _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG | _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG | _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
  // Unbuffered: every trace/result line reaches the log even if the engine
  // misbehaves later.
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  Options opt;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&]() -> const char* {
      if (i + 1 >= argc) return nullptr;
      return argv[++i];
    };
    if (arg == "--rime-dll") {
      const char* v = value();
      if (!v) return PrintUsageError("--rime-dll needs a value");
      opt.rime_dll = v;
    } else if (arg == "--shared-data-dir") {
      const char* v = value();
      if (!v) return PrintUsageError("--shared-data-dir needs a value");
      opt.shared_data_dir = v;
    } else if (arg == "--user-data-dir") {
      const char* v = value();
      if (!v) return PrintUsageError("--user-data-dir needs a value");
      opt.user_data_dir = v;
      opt.user_dir_from_temp = false;
    } else if (arg == "--schema") {
      const char* v = value();
      if (!v) return PrintUsageError("--schema needs a value");
      opt.schema = v;
    } else if (arg == "--resources-dir") {
      const char* v = value();
      if (!v) return PrintUsageError("--resources-dir needs a value");
      opt.resources_dir = v;
    } else if (arg == "--cases") {
      const char* v = value();
      if (!v) return PrintUsageError("--cases needs a value");
      opt.cases_path = v;
    } else if (arg == "--cases-only") {
      opt.cases_only = true;
    } else if (arg == "--segment-cases" || arg == "--segment-case") {
      const char* v = value();
      if (!v) return PrintUsageError("segment case option needs a value");
      (arg == "--segment-cases" ? opt.segment_cases : opt.segment_case) = v;
    } else if (arg == "--quality-cases" || arg == "--quality-case" ||
               arg == "--quality-phase") {
      const char* v = value();
      if (!v) return PrintUsageError("quality option needs a value");
      if (arg == "--quality-cases") opt.quality_cases = v;
      else if (arg == "--quality-case") opt.quality_case = v;
      else opt.quality_phase = v;
    } else if (arg == "--require-prepared") {
      opt.require_prepared = true;
    } else if (arg == "--keep") {
      opt.keep_user_dir = true;
    } else {
      std::printf("unknown arg: %s\n", arg.c_str());
      return PrintUsageError(arg.c_str());
    }
  }
  if ((!opt.segment_case.empty() && opt.segment_cases.empty()) ||
      (!opt.segment_cases.empty() &&
       (opt.resources_dir.empty() || !opt.cases_path.empty() || opt.cases_only))) {
    return PrintUsageError("--segment-cases needs --resources-dir and runs on its own");
  }
  if (!opt.segment_cases.empty()) opt.schema = "autoime_pinyin";
  if (!opt.quality_cases.empty() || !opt.quality_phase.empty() ||
      !opt.quality_case.empty()) {
    if (opt.quality_cases.empty() || opt.quality_phase.empty() ||
        opt.resources_dir.empty() || opt.user_data_dir.empty() ||
        !opt.cases_path.empty() || opt.cases_only || !opt.segment_cases.empty())
      return PrintUsageError("quality replay needs a corpus, phase, resources and isolated profile");
    if (!opt.rime_dll.empty()) _putenv_s("AUTOIME_RIME_DLL", opt.rime_dll.c_str());
    if (!opt.shared_data_dir.empty())
      _putenv_s("AUTOIME_RIME_SHARED_DATA_DIR", opt.shared_data_dir.c_str());
    return RunQualityCases(opt.quality_cases, opt.quality_case, opt.quality_phase,
                           opt.resources_dir, opt.user_data_dir);
  }
  if (opt.require_prepared &&
      (!opt.cases_only || opt.cases_path.empty() || opt.user_data_dir.empty() ||
       !opt.resources_dir.empty())) {
    return PrintUsageError("--require-prepared needs --cases-only, --cases and "
                           "--user-data-dir, without --resources-dir");
  }

  // ------------------------------------------------- resolve dll + data dirs
  std::string weasel_root;
  const bool have_registry = ReadWeaselRootFromRegistry(&weasel_root);
  TRACE("registry WeaselRoot=%s",
        have_registry ? weasel_root.c_str() : "(not found)");

  if (opt.rime_dll.empty()) {
    if (have_registry) opt.rime_dll = JoinPath(weasel_root, "rime.dll");
    if (opt.rime_dll.empty() || !FileExists(opt.rime_dll)) {
      std::printf(
          "ERROR [missing-dll] rime.dll not found.\n"
          "  searched: registry WeaselRoot\\rime.dll (%s)\n"
          "  fix: install Weasel 0.17.4 x64 or pass --rime-dll PATH\n",
          opt.rime_dll.c_str());
      return 2;
    }
  }
  if (!FileExists(opt.rime_dll)) {
    std::printf("ERROR [missing-dll] --rime-dll path not found: %s\n",
                opt.rime_dll.c_str());
    return 2;
  }

  if (opt.shared_data_dir.empty()) {
    if (!have_registry) {
      std::printf(
          "ERROR [missing-dll] WeaselRoot not in registry and no "
          "--shared-data-dir given\n");
      return 2;
    }
    opt.shared_data_dir = JoinPath(weasel_root, "data");
  }
  const std::string schema_file =
      JoinPath(opt.shared_data_dir, opt.schema + ".schema.yaml");
  const bool schema_in_resources =
      !opt.resources_dir.empty() &&
      FileExists(JoinPath(opt.resources_dir, opt.schema + ".schema.yaml"));
  const bool schema_prepared = opt.require_prepared &&
      FileExists(JoinPath(JoinPath(opt.user_data_dir, "build"),
                          opt.schema + ".schema.yaml"));
  if (!FileExists(schema_file) && !schema_in_resources && !schema_prepared) {
    std::printf(
        "ERROR [missing-schema] schema file not found: %s\n"
        "  fix: pass --shared-data-dir DIR containing %s.schema.yaml\n",
        schema_file.c_str(), opt.schema.c_str());
    return 3;
  }

  // ------------------------------------------------------ prepare user dir
  if (opt.user_data_dir.empty()) {
    char temp[MAX_PATH]{};
    GetTempPathA(MAX_PATH, temp);
    char uniq[64];
    std::snprintf(uniq, sizeof(uniq), "autoime-probe-%lu",
                  static_cast<unsigned long>(GetTickCount()));
    opt.user_data_dir = JoinPath(temp, uniq);
    if (FileExists(opt.user_data_dir)) {
      std::printf("ERROR user dir already exists (not empty): %s\n",
                  opt.user_data_dir.c_str());
      return 4;
    }
  }
  if (!CreateDirectoryA(opt.user_data_dir.c_str(), nullptr)) {
    const DWORD err = GetLastError();
    if (err != ERROR_ALREADY_EXISTS || !opt.user_dir_from_temp) {
      if (err != ERROR_ALREADY_EXISTS) {
        std::printf("ERROR cannot create user dir %s (GetLastError=%lu)\n",
                    opt.user_data_dir.c_str(), err);
        return 4;
      }
    }
    if (err == ERROR_ALREADY_EXISTS && opt.user_dir_from_temp) {
      std::printf("ERROR user dir already exists (not empty): %s\n",
                  opt.user_data_dir.c_str());
      return 4;
    }
  }
  TRACE("user_data_dir=%s%s", opt.user_data_dir.c_str(),
        opt.user_dir_from_temp ? " (fresh, empty)" : "");

  if (!opt.segment_cases.empty()) {
    _putenv_s("AUTOIME_RIME_DLL", opt.rime_dll.c_str());
    _putenv_s("AUTOIME_RIME_SHARED_DATA_DIR", opt.shared_data_dir.c_str());
    _putenv_s("AUTOIME_RIME_SCHEMA", "autoime_pinyin");
    const int result = RunSegmentCases(opt.segment_cases, opt.segment_case,
                                       opt.resources_dir, opt.user_data_dir);
    if (opt.user_dir_from_temp && !opt.keep_user_dir)
      RemoveTreeRecursively(opt.user_data_dir);
    return result;
  }

  // Pin the schema list to the requested schema via a user-level patch.
  // Same bytes as the engine's own pin (RimeEngine::WriteDefaultCustomYaml)
  // and, like it, only written when they differ: rewriting an identical file
  // gives it a new time, which librime's build info takes as "every schema
  // changed" and makes even a non-full maintenance rebuild every prism.
  if (!opt.require_prepared) {
    std::string wanted =
        "# AutoIME (PLAN-070): pinned schema list with Luna fallback\n"
        "patch:\n"
        "  schema_list:\n"
        "    - schema: " + opt.schema + "\n";
    if (opt.schema != "luna_pinyin_simp")
      wanted += "    - schema: luna_pinyin_simp\n";
    if (!WriteTextIfChanged(JoinPath(opt.user_data_dir, "default.custom.yaml"),
                            wanted)) {
      std::printf("ERROR cannot write %s\n",
                  JoinPath(opt.user_data_dir, "default.custom.yaml").c_str());
      return 4;
    }
  }
  if (!opt.resources_dir.empty()) {
    std::string copy_error;
    const int copied =
        CopyAutoIMEResources(opt.resources_dir, opt.user_data_dir, &copy_error);
    if (copied < 0) {
      std::printf("ERROR [resources] %s (dir=%s)\n", copy_error.c_str(),
                  opt.resources_dir.c_str());
      if (!opt.keep_user_dir) RemoveTreeRecursively(opt.user_data_dir);
      return 4;
    }
    TRACE("resources copied=%d from %s", copied, opt.resources_dir.c_str());
  }

  // ------------------------------------------------------------ load engine
  Rime rime;
  std::string error;
  if (!rime.Load(opt.rime_dll, &error)) {
    std::printf("ERROR [missing-dll] cannot load %s: %s\n",
                opt.rime_dll.c_str(), error.c_str());
    if (!opt.keep_user_dir) RemoveTreeRecursively(opt.user_data_dir);
    return 2;
  }
  const char* rime_version_raw =
      RIME_PROVIDED(rime.api, get_version) ? rime.api->get_version()
                                           : "n/a";
  // Copy immediately: not safe to dereference the engine-owned pointer after
  // finalize().
  const std::string rime_version = rime_version_raw ? rime_version_raw : "n/a";
  TRACE("rime.dll loaded: path=%s file_version=%s librime_version=%s "
        "probe_bits=%d",
        opt.rime_dll.c_str(), DllFileVersion(opt.rime_dll).c_str(),
        rime_version.c_str(),
        static_cast<int>(sizeof(void*) * 8));

  // ------------------------------------------------------------ deploy
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = opt.shared_data_dir.c_str();
  traits.user_data_dir = opt.user_data_dir.c_str();
  traits.distribution_name = "AutoIME";
  traits.distribution_code_name = "autoime-probe";
  traits.distribution_version = "0.1.0";
  traits.app_name = "rime.autoime-probe";

  rime.api->set_notification_handler(ProbeNotificationHandler, nullptr);
  TRACE("setup(shared=%s user=%s)", opt.shared_data_dir.c_str(),
        opt.user_data_dir.c_str());
  LARGE_INTEGER init_start{}, init_end{}, deploy_start{}, deploy_end{}, deploy_freq{};
  QueryPerformanceCounter(&init_start);
  rime.api->setup(&traits);
  QueryPerformanceCounter(&deploy_start);
  TRACE("initialize");
  rime.api->initialize(&traits);
  QueryPerformanceCounter(&init_end);
  QueryPerformanceFrequency(&deploy_freq);
  TRACE("initialized (setup+initialize_ms=%lld)",
        deploy_freq.QuadPart
            ? (init_end.QuadPart - init_start.QuadPart) * 1000 /
                  deploy_freq.QuadPart
            : 0);
  // With --cases-only the profile was prepared and compiled by the engine.
  // When the build stamp the engine left after its validated maintenance
  // matches every input (resources, tables, user sources, shared data, build
  // listing, librime), the compiled output is exactly what that maintenance
  // produced, so no maintenance runs here: this process only loads it and
  // replays the corpus. It can fail on stale output, never pass on a rebuild
  // of its own. A stale or missing stamp keeps the full maintenance.
  {
    const char* rime_ver =
        RIME_PROVIDED(rime.api, get_version) ? rime.api->get_version() : nullptr;
    const bool stamped = opt.cases_only &&
                         deployment::BuildStampMatches(
                             opt.user_data_dir, opt.shared_data_dir,
                             rime_ver ? rime_ver : "");
    if (opt.require_prepared && !stamped) {
      std::printf("ERROR [stale-preparation] profile build stamp does not match\n");
      rime.api->finalize();
      return 4;
    }
    TRACE("start_maintenance(%s)",
          stamped ? "skipped: build stamp matched, loading the engine's build"
                  : "full_check=True");
    if (!stamped) rime.api->start_maintenance(True);
  }
  if (rime.api->is_maintenance_mode()) {
    TRACE("maintenance running, joining thread");
    rime.api->join_maintenance_thread();
  }
  QueryPerformanceCounter(&deploy_end);
  QueryPerformanceFrequency(&deploy_freq);
  const long long deploy_ms =
      deploy_freq.QuadPart
          ? (deploy_end.QuadPart - deploy_start.QuadPart) * 1000 /
                deploy_freq.QuadPart
          : 0;
  TRACE("maintenance done (deploy_ms=%lld)", deploy_ms);

  // ---------------------------------------------------- schema sanity check
  const RimeSessionId session = rime.api->create_session();
  TRACE("create_session -> %zu", static_cast<size_t>(session));
  if (session == 0) {
    std::printf("ERROR [deploy] create_session returned 0\n");
    if (!opt.keep_user_dir) RemoveTreeRecursively(opt.user_data_dir);
    rime.api->finalize();
    return 4;
  }
  // The profile remembers its last selected schema in user.yaml (a previous
  // run may have ended on the Luna fallback). The probe replays against the
  // schema it was asked for, exactly as the IME's own validation selects it.
  if (RIME_PROVIDED(rime.api, select_schema))
    rime.api->select_schema(session, opt.schema.c_str());
  std::string schema_id, schema_name;
  if (!rime.GetStatusSchema(session, &schema_id, &schema_name) ||
      schema_id != opt.schema) {
    std::printf(
        "ERROR [deploy] current schema is '%s' (name '%s'), expected '%s'; "
        "deployment of %s likely failed (see notify lines above)\n",
        schema_id.c_str(), schema_name.c_str(), opt.schema.c_str(),
        schema_file.c_str());
    rime.api->destroy_session(session);
    if (!opt.keep_user_dir) RemoveTreeRecursively(opt.user_data_dir);
    rime.api->finalize();
    return 4;
  }
  TRACE("schema current: id=%s name=%s", schema_id.c_str(),
        schema_name.c_str());

  // ---------------------------------------------------------------- tests
  std::vector<TestResult> results;
  CasesStats cases_stats;

  // PLAN-071 T-01: shared platform-agnostic cases replay first, on the same
  // blank user data (read-only), then the built-in behavioral suite.
  if (!opt.cases_path.empty()) {
    std::string cases_error;
    if (!RunSharedCases(rime, session, opt.cases_path, &results, &cases_stats,
                        &cases_error)) {
      std::printf("ERROR [cases] %s\n", cases_error.c_str());
      rime.api->destroy_session(session);
      if (!opt.keep_user_dir) RemoveTreeRecursively(opt.user_data_dir);
      rime.api->finalize();
      return 4;
    }
  }

  if (!opt.cases_only) {
  // t1: nihao -> "ni hao" -> select #1 -> exactly one commit "你好"
  {
    TestResult r{"t1_first_commit", false, ""};
      const long long case_start = NowUs();
    std::string preedit;
    bool ok = rime.TypeString(session, "nihao");
    ok = ok && rime.GetPreedit(session, &preedit);
    TRACE("t1 preedit after nihao: '%s'", preedit.c_str());
    const std::string expected_preedit = "ni hao";
    if (!ok) {
      r.detail = "process_key or get_context failed";
    } else if (preedit != expected_preedit) {
      r.detail = "preedit='" + preedit + "' expected='" + expected_preedit +
                 "'";
    } else {
      std::string first;
      rime.GetFirstCandidate(session, &first);
      Rime::Page page;
      rime.GetPage(session, &page);
      const std::string label = page.labels.empty() ? "1" : page.labels[0];
      TRACE("t1 first candidate: '%s' label='%s'", first.c_str(),
            label.c_str());
      ok = rime.SelectLabel(session, label);  // select candidate #1
      bool has = false;
      const std::string committed = rime.TakeCommit(session, &has);
      TRACE("t1 commit: has=%d text='%s'", has, committed.c_str());
      std::string preedit_after;
      rime.GetPreedit(session, &preedit_after);
      bool has2 = false;
      rime.TakeCommit(session, &has2);
      TRACE("t1 second get_commit: has=%d (must be 0)", has2);
      if (!ok) {
        r.detail = "select key '1' not consumed";
      } else if (!has) {
        r.detail = "no commit after selecting candidate #1";
      } else if (committed != "\xE4\xBD\xA0\xE5\xA5\xBD") {
        r.detail = "commit text='" + committed + "' expected='你好'";
      } else if (!preedit_after.empty()) {
        r.detail = "composition not empty after commit: '" + preedit_after +
                   "'";
      } else if (has2) {
        r.detail = "more than one commit produced";
      } else {
        r.pass = true;
      }
    }
    r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
  }

  // t2: "ni" + Esc cancels, no commit
  {
    rime.api->clear_composition(session);
    TestResult r{"t2_cancel", false, ""};
      const long long case_start = NowUs();
    bool ok = rime.TypeString(session, "ni");
    std::string preedit;
    ok = ok && rime.GetPreedit(session, &preedit);
    const bool esc_consumed = rime.TypeKey(session, kKeysymEscape, "Esc");
    std::string preedit_after;
    rime.GetPreedit(session, &preedit_after);
    bool has = false;
    rime.TakeCommit(session, &has);
    TRACE("t2 preedit='%s' esc_consumed=%d after='%s' commit=%d",
          preedit.c_str(), esc_consumed, preedit_after.c_str(), has);
    if (!ok || preedit.empty()) {
      r.detail = "could not compose 'ni'";
    } else if (!esc_consumed) {
      r.detail = "Esc not consumed";
    } else if (!preedit_after.empty()) {
      r.detail = "composition still '" + preedit_after + "' after Esc";
    } else if (has) {
      r.detail = "commit produced after Esc (must be none)";
    } else {
      r.pass = true;
    }
    r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
  }

  // t3: two sessions isolated (composition + candidates)
  {
    TestResult r{"t3_two_sessions", false, ""};
      const long long case_start = NowUs();
    const RimeSessionId s2 = rime.api->create_session();
    TRACE("create_session(2nd) -> %zu", static_cast<size_t>(s2));
    bool ok = s2 != 0 && s2 != session;
    // fresh state for the first session
    rime.api->clear_composition(session);
    ok = ok && rime.TypeString(session, "ni");
    ok = ok && rime.TypeString(s2, "hao");
    std::string pre1, pre2, cand1, cand2;
    ok = ok && rime.GetPreedit(session, &pre1);
    ok = ok && rime.GetPreedit(s2, &pre2);
    ok = ok && rime.GetFirstCandidate(session, &cand1);
    ok = ok && rime.GetFirstCandidate(s2, &cand2);
    bool has1 = false, has2 = false;
    rime.TakeCommit(session, &has1);
    rime.TakeCommit(s2, &has2);
    TRACE("t3 A: preedit='%s' cand0='%s' B: preedit='%s' cand0='%s' "
          "commits=%d/%d",
          pre1.c_str(), cand1.c_str(), pre2.c_str(), cand2.c_str(), has1,
          has2);
    if (!ok) {
      r.detail = "engine calls failed";
    } else if (pre1 != "ni") {
      r.detail = "A preedit='" + pre1 + "' expected 'ni'";
    } else if (pre2 != "hao") {
      r.detail = "B preedit='" + pre2 + "' expected 'hao'";
    } else if (cand1.empty() || cand2.empty()) {
      r.detail = "missing candidates";
    } else if (cand1 == cand2) {
      r.detail = "candidate lists not isolated: both '" + cand1 + "'";
    } else if (has1 || has2) {
      r.detail = "unexpected commits";
    } else {
      r.pass = true;
    }
    r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    rime.api->destroy_session(s2);
  }

  // ------------------------------------- PLAN-070 T-03 schema/candidate suite
  if (!opt.resources_dir.empty()) {
    const std::string kNiHao = "\xE4\xBD\xA0\xE5\xA5\xBD";          // 你好
    const std::string kNeiHe = "\xE5\x86\x85\xE6\xA0\xB8";          // 内核
    const std::string kZengLiang =
        "\xE5\xA2\x9E\xE9\x87\x8F\xE7\xBC\x96\xE8\xAF\x91";         // 增量编译
    const std::string kZiCeDuanYu =
        "\xE8\x87\xAA\xE6\xB5\x8B\xE7\x9F\xAD\xE8\xAF\xAD";         // 自测短语
    const std::string kGaoSuHuanCun =
        "\xE9\xAB\x98\xE9\x80\x9F\xE7\xBC\x93\xE5\xAD\x98";         // 高速缓存

    // t4: the deployed schema id is read back from a NEW session.
    {
      TestResult r{"t4_schema_identity", false, ""};
      const long long case_start = NowUs();
      const RimeSessionId probe_session = rime.api->create_session();
      std::string id, name;
      const bool ok = probe_session != 0 &&
                      rime.GetStatusSchema(probe_session, &id, &name) &&
                      id == opt.schema;
      TRACE("t4 new-session schema id=%s name=%s expected=%s", id.c_str(),
            name.c_str(), opt.schema.c_str());
      if (!ok)
        r.detail = "schema id='" + id + "' expected '" + opt.schema + "'";
      else
        r.pass = true;
      if (probe_session) rime.api->destroy_session(probe_session);
      r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    }

    // t5: "nh" keeps the 你好 / 内核 ambiguity; labels are the schema's real
    // (non-numeric) labels and pressing one commits exactly the shown item.
    {
      rime.api->clear_composition(session);
      TestResult r{"t5_abbrev_label_select", false, ""};
      const long long case_start = NowUs();
      Rime::Page page;
      bool ok = rime.TypeString(session, "nh");
      bool saw_ni = false;
      int pick = -1;
      std::string expected, label;
      for (int p = 0; ok && p < 3; ++p) {
        ok = rime.GetPage(session, &page);
        if (!ok) break;
        for (size_t i = 0; i < page.texts.size(); ++i) {
          if (page.texts[i] == kNiHao) saw_ni = true;
          if (pick < 0 && page.texts[i] == kNeiHe && !page.labels[i].empty()) {
            pick = static_cast<int>(i);
            expected = page.texts[i];
            label = page.labels[i];
          }
        }
        {
          std::string joined;
          for (const std::string& text : page.texts) joined += text + "|";
          TRACE("t5 page=%d slice=[%s]", page.page_no, joined.c_str());
        }
        if (pick >= 0 || page.is_last_page) break;
        rime.TypeKey(session, 0xff56, "Page_Down");
      }
      TRACE("t5 preedit='%s' select_keys='%s' page_size=%d page=%d "
            "texts=%zu labels=%zu pick=%d label='%s' saw_ni=%d",
            page.preedit.c_str(), page.select_keys.c_str(), page.page_size,
            page.page_no, page.texts.size(), page.labels.size(), pick,
            label.c_str(), saw_ni);
      if (!ok) {
        r.detail = "type/get_context failed";
      } else if (!saw_ni) {
        r.detail = "\xE4\xBD\xA0\xE5\xA5\xBD missing from 'nh' candidates";
      } else if (pick < 0) {
        r.detail =
            "\xE5\x86\x85\xE6\xA0\xB8 missing from 'nh' candidates (ambiguity lost)";
      } else if (page.labels.size() != page.texts.size()) {
        r.detail = "labels do not match the engine page: count=" +
                   std::to_string(page.labels.size());
      } else {
        ok = rime.SelectLabel(session, label);
        bool has = false;
        const std::string committed = rime.TakeCommit(session, &has);
        std::string after;
        rime.GetPreedit(session, &after);
        bool has2 = false;
        rime.TakeCommit(session, &has2);
        TRACE("t5 committed='%s' expected='%s' after='%s'", committed.c_str(),
              expected.c_str(), after.c_str());
        if (!ok)
          r.detail = "label key not consumed";
        else if (!has || committed != expected)
          r.detail = "commit='" + committed + "' expected='" + expected + "'";
        else if (!after.empty())
          r.detail = "composition not empty after commit: '" + after + "'";
        else if (has2)
          r.detail = "more than one commit produced";
        else
          r.pass = true;
      }
      r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    }
    // t6: full pinyin of a project term reaches the term candidate and shows
    // it (cross-page search), then the shown label commits it once.
    {
      rime.api->clear_composition(session);
      TestResult r{"t6_project_term", false, ""};
      const long long case_start = NowUs();
      bool ok = rime.TypeString(session, "zengliangbianyi");
      Rime::Page page;
      int found = -1;
      for (int p = 0; ok && p < 3; ++p) {
        ok = rime.GetPage(session, &page);
        found = ok ? rime.FindOnPage(page, kZengLiang) : -1;
        if (found >= 0 || page.is_last_page) break;
        rime.TypeKey(session, 0xff56, "Page_Down");
      }
      TRACE("t6 preedit='%s' page=%d found=%d candidates=%zu",
            page.preedit.c_str(), page.page_no, found, page.texts.size());
      if (!ok) {
        r.detail = "engine calls failed";
      } else if (found < 0) {
        r.detail = "增量编译 missing from 'zengliangbianyi' candidates";
      } else {
        const std::string expected = page.texts[found];
        const std::string label = page.labels[found];
        ok = rime.SelectLabel(session, label);
        bool has = false;
        const std::string committed = rime.TakeCommit(session, &has);
        bool has2 = false;
        rime.TakeCommit(session, &has2);
        TRACE("t6 label=%s expected='%s' committed='%s'", label.c_str(),
              expected.c_str(), committed.c_str());
        if (!ok)
          r.detail = "label not consumed";
        else if (!has || committed != expected)
          r.detail = "commit='" + committed + "' expected='" + expected + "'";
        else if (has2)
          r.detail = "more than one commit produced";
        else
          r.pass = true;
      }
      r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    }

    // t7: explicit mixed alias "ros" produces "ROS 2" (letter-only code; digits are
    {
      rime.api->clear_composition(session);
      TestResult r{"t7_mixed_english", false, ""};
      const long long case_start = NowUs();
      bool ok = rime.TypeString(session, "ros");
      Rime::Page page;
      int found = -1;
      for (int p = 0; ok && p < 3; ++p) {
        ok = rime.GetPage(session, &page);
        found = ok ? rime.FindOnPage(page, "ROS 2") : -1;
        if (found >= 0 || page.is_last_page) break;
        rime.TypeKey(session, 0xff56, "Page_Down");
      }
      TRACE("t7 preedit='%s' found=%d candidates=%zu", page.preedit.c_str(),
            found, page.texts.size());
      if (!ok) {
        r.detail = "engine calls failed";
      } else if (found < 0) {
        r.detail = "'ROS 2' missing from 'ros' candidates";
      } else {
        const std::string expected = page.texts[found];
        const std::string label = page.labels[found];
        ok = rime.SelectLabel(session, label);
        bool has = false;
        const std::string committed = rime.TakeCommit(session, &has);
        TRACE("t7 label=%s committed='%s'", label.c_str(), committed.c_str());
        if (!ok)
          r.detail = "label not consumed";
        else if (!has || committed != expected)
          r.detail = "commit='" + committed + "' expected='" + expected + "'";
        else
          r.pass = true;
      }
      r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    }

  // t8: user-editable phrase file: add -> redeploy -> reachable; remove ->
    // redeploy -> gone. This is the "增删并重新部署生效" contract.
    {
      TestResult r{"t8_custom_phrase_redeploy", false, ""};
      const long long case_start = NowUs();
      // First check the phrase shipped in the resource file: if that is not
      // reachable, the custom_phrase translator itself is not active.
      rime.api->clear_composition(session);
      Rime::Page shipped;
      const bool shipped_ok = rime.TypeString(session, "gaosuhuancun") &&
                              rime.GetPage(session, &shipped);
      const int shipped_idx =
          shipped_ok ? rime.FindOnPage(shipped, kGaoSuHuanCun) : -1;
      TRACE("t8 shipped phrase idx=%d candidates=%zu", shipped_idx,
            shipped.texts.size());
      rime.api->clear_composition(session);
      const std::string phrase_path =
          JoinPath(opt.user_data_dir, "custom_phrase.txt");
      auto write_phrase = [&](const std::string& body) {
        FILE* f = std::fopen(phrase_path.c_str(), "wb");
        if (!f) return false;
        std::fputs(body.c_str(), f);
        std::fclose(f);
        return true;
      };
      const std::string code = "testphrase";
      bool ok = write_phrase("# AutoIME probe phrase\n" + kZiCeDuanYu + "\t" +
                             code + "\t1\n") &&
                rime.Restart(traits);
      RimeSessionId s3 = ok ? rime.api->create_session() : 0;
      ok = ok && s3 != 0;
      Rime::Page page;
      ok = ok && rime.TypeString(s3, code.c_str()) && rime.GetPage(s3, &page);
      const int add_idx = ok ? rime.FindOnPage(page, kZiCeDuanYu) : -1;
      const std::string label =
          (ok && add_idx >= 0 && add_idx < static_cast<int>(page.labels.size()))
              ? page.labels[add_idx]
              : std::string();
      bool committed_ok = false;
      if (add_idx >= 0 && !label.empty()) {
        committed_ok = rime.SelectLabel(s3, label);
        bool has = false;
        const std::string committed = rime.TakeCommit(s3, &has);
        committed_ok = committed_ok && has && !committed.empty();
      }
      // Removal: rewrite the file without the phrase and redeploy.
      const bool removed =
          write_phrase("# AutoIME probe phrase removed\n") && rime.Restart(traits);
      RimeSessionId s4 = removed ? rime.api->create_session() : 0;
      bool gone = false;
      if (s4) {
        Rime::Page after;
        if (rime.TypeString(s4, code.c_str()) && rime.GetPage(s4, &after)) {
          gone = true;
          for (int p = 0; p < 3; ++p) {
            if (rime.FindOnPage(after, kZiCeDuanYu) >= 0) {
              gone = false;
              break;
            }
            if (after.is_last_page) break;
            rime.TypeKey(s4, 0xff56, "Page_Down");
            if (!rime.GetPage(s4, &after)) break;
          }
        }
        rime.api->destroy_session(s4);
      }
      TRACE("t8 add_idx=%d label='%s' committed_ok=%d removed=%d gone=%d",
            add_idx, label.c_str(), committed_ok, removed, gone);
      if (shipped_idx < 0)
        r.detail = "shipped custom phrase 'gaosuhuancun' not reachable";
      else if (!ok)
        r.detail = "phrase add/deploy failed";
      else if (add_idx < 0)
        r.detail = "added phrase not reachable after redeploy";
      else if (!committed_ok)
        r.detail = "added phrase did not commit";
      else if (!gone)
        r.detail = "removed phrase still reachable after redeploy";
      else
        r.pass = true;
      if (s3) rime.api->destroy_session(s3);
      // Restore the shipped phrase file (best effort; temp dirs are deleted).
      CopyResourceFile(opt.resources_dir, "custom_phrase.txt",
                       opt.user_data_dir, false);
      r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    }

    // t9: an explicit schema choice still works, including the Luna fallback.
    {
      TestResult r{"t9_fallback_luna", false, ""};
      const long long case_start = NowUs();
      RimeSessionId s5 = rime.api->create_session();
      std::string id, name;
      bool ok = s5 != 0 && RIME_PROVIDED(rime.api, select_schema) &&
                rime.api->select_schema(s5, "luna_pinyin_simp");
      if (ok) rime.GetStatusSchema(s5, &id, &name);
      ok = ok && id == "luna_pinyin_simp";
      bool ascii = false, disabled = false;
      if (ok && RIME_PROVIDED(rime.api, get_status)) {
        RIME_STRUCT(RimeStatus, status);
        if (rime.api->get_status(s5, &status)) {
          ascii = status.is_ascii_mode != 0;
          disabled = status.is_disabled != 0;
          rime.api->free_status(&status);
        }
      }
      TRACE("t9 after select: ascii=%d disabled=%d", ascii, disabled);
      if (ascii && RIME_PROVIDED(rime.api, set_option))
        rime.api->set_option(s5, "ascii_mode", False);
      Rime::Page page;
      ok = ok && rime.TypeString(s5, "nihao") && rime.GetPage(s5, &page);
      const int idx = ok ? rime.FindOnPage(page, kNiHao) : -1;
      bool committed_ok = false;
      if (idx >= 0) {
        std::string label = page.labels[idx];
        if (label.empty()) label = std::string(1, static_cast<char>('1' + idx));
        committed_ok = rime.SelectLabel(s5, label);
        bool has = false;
        const std::string committed = rime.TakeCommit(s5, &has);
        committed_ok = committed_ok && has && !committed.empty();
      }
      TRACE("t9 schema=%s name=%s idx=%d committed=%d", id.c_str(),
            name.c_str(), idx, committed_ok);
      if (!ok)
        r.detail = "explicit luna_pinyin_simp selection failed";
      else if (idx < 0)
        r.detail = "你好 missing under luna_pinyin_simp";
      else if (!committed_ok)
        r.detail = "luna_pinyin_simp commit failed";
      else
        r.pass = true;
      if (s5) rime.api->destroy_session(s5);
      r.ms = (NowUs() - case_start) / 1000.0;
    results.push_back(r);
    }

    // t10: a half-typed syllable ("nih") still composes and its shown label
    // commits exactly the displayed candidate.
    {
      TestResult r{"t10_partial_syllable", false, ""};
      const long long case_start = NowUs();
      // t8 restarted the engine, so use a fresh session.
      RimeSessionId s6 = rime.api->create_session();
      Rime::Page page;
      bool ok = s6 != 0 && rime.TypeString(s6, "nih") &&
                rime.GetPage(s6, &page);
      const bool has = ok && !page.texts.empty();
      bool committed_ok = false;
      std::string expected, committed;
      if (has) {
        expected = page.texts[0];
        const std::string label =
            (page.labels.empty() || page.labels[0].empty())
                ? std::string("1")
                : page.labels[0];
        committed_ok = rime.SelectLabel(s6, label);
        bool got = false;
        committed = rime.TakeCommit(s6, &got);
        committed_ok = committed_ok && got && committed == expected;
      }
      TRACE("t10 preedit='%s' candidates=%zu first='%s' committed='%s'",
            page.preedit.c_str(), page.texts.size(),
            page.texts.empty() ? "" : page.texts[0].c_str(), committed.c_str());
      if (!ok)
        r.detail = "engine calls failed";
      else if (!has)
        r.detail = "no labeled candidate for 'nih'";
      else if (!committed_ok)
        r.detail = "commit='" + committed + "' expected='" + expected + "'";
      else
        r.pass = true;
      if (s6) rime.api->destroy_session(s6);
      r.ms = (NowUs() - case_start) / 1000.0;
      results.push_back(r);
    }

    // t11: PLAN-073 V-03 - commit, continue typing after a partial commit,
    // cancel, and "exactly one commit" on the frozen short phrase.
    {
      const std::string kNinHaoShiJie =
          "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";      // 你好世界
      TestResult r{"t11_partial_commit", false, ""};
      const long long case_start = NowUs();
      const RimeSessionId s = rime.api->create_session();
      bool ok = s != 0;
      // Full phrase: the committed text is the displayed first candidate and
      // exactly one commit is produced.
      Rime::Page page;
      ok = ok && rime.TypeString(s, "nihaoshijie") && rime.GetPage(s, &page);
      const std::string phrase = page.texts.empty() ? "" : page.texts[0];
      bool first_ok = false, first_single = true;
      if (ok && !phrase.empty()) {
        const std::string label =
            (page.labels.empty() || page.labels[0].empty()) ? "1"
                                                            : page.labels[0];
        first_ok = rime.SelectLabel(s, label);
        bool has = false;
        const std::string committed = rime.TakeCommit(s, &has);
        first_ok = first_ok && has && committed == phrase;
        bool has2 = false;
        rime.TakeCommit(s, &has2);
        first_single = !has2;
      }
      // Partial commit then continue: 你好, then a fresh composition 世界.
      bool continue_ok = ok;
      if (continue_ok) {
        rime.api->clear_composition(s);
        Rime::Page p;
        const bool typed1 = rime.TypeString(s, "nihao");
        const bool page1 = typed1 && rime.GetPage(s, &p);
        const int idx = page1 ? rime.FindOnPage(p, kNiHao) : -1;
        bool has = false;
        std::string text;
        bool picked = false;
        if (idx >= 0 && idx < static_cast<int>(p.labels.size())) {
          const std::string label =
              p.labels[idx].empty() ? std::string(1, static_cast<char>('1' + idx))
                                    : p.labels[idx];
          picked = rime.SelectLabel(s, label);
          text = rime.TakeCommit(s, &has);
        }
        TRACE("t11 partial typed=%d page=%d idx=%d picked=%d has=%d text='%s'",
              typed1, page1, idx, picked, has, text.c_str());
        continue_ok = picked && has && text == kNiHao;
        if (continue_ok) {
          Rime::Page q;
          const bool typed2 = rime.TypeString(s, "shijie");
          const bool page2 = typed2 && rime.GetPage(s, &q);
          TRACE("t11 continue typed=%d page=%d preedit='%s' cands=%zu",
                typed2, page2, q.preedit.c_str(), q.texts.size());
          continue_ok = typed2 && page2 && !q.preedit.empty() && !q.texts.empty();
          if (continue_ok) {
            // The continuation must behave like a fresh composition: commit
            // exactly the displayed first candidate, once.
            const std::string shown = q.texts[0];
            const std::string label =
                (q.labels.empty() || q.labels[0].empty()) ? "1" : q.labels[0];
            bool has2 = false;
            const bool picked2 = rime.SelectLabel(s, label);
            const std::string text = rime.TakeCommit(s, &has2);
            bool has3 = false;
            rime.TakeCommit(s, &has3);
            TRACE("t11 continue label='%s' picked=%d has=%d text='%s' extra=%d",
                  label.c_str(), picked2, has2, text.c_str(), has3);
            continue_ok = picked2 && has2 && text == shown && !has3;
          }
        }
      }
      // Cancel after a partial commit: no composition and no commit remains.
      bool cancel_ok = ok;
      if (cancel_ok) {
        rime.api->clear_composition(s);
        Rime::Page p;
        cancel_ok = rime.TypeString(s, "nihao") && rime.GetPage(s, &p);
        const int idx = cancel_ok ? rime.FindOnPage(p, kNiHao) : -1;
        bool has = false;
        if (idx >= 0 && idx < static_cast<int>(p.labels.size())) {
          const std::string label =
              p.labels[idx].empty() ? std::string(1, static_cast<char>('1' + idx))
                                    : p.labels[idx];
          cancel_ok = rime.SelectLabel(s, label);
          cancel_ok = cancel_ok && rime.TakeCommit(s, &has) == kNiHao && has;
        } else {
          cancel_ok = false;
        }
        if (cancel_ok) {
          std::string preedit;
          cancel_ok = rime.TypeString(s, "shijie") &&
                      rime.GetPreedit(s, &preedit) && !preedit.empty();
          const bool esc = rime.TypeKey(s, kKeysymEscape, "Esc");
          std::string after;
          rime.GetPreedit(s, &after);
          bool has2 = false;
          rime.TakeCommit(s, &has2);
          cancel_ok = cancel_ok && esc && after.empty() && !has2;
        }
      }
      TRACE("t11 phrase='%s' first_ok=%d single=%d continue=%d cancel=%d",
            phrase.c_str(), first_ok, first_single, continue_ok, cancel_ok);
      if (!ok)
        r.detail = "engine calls failed";
      else if (phrase != kNinHaoShiJie)
        r.detail = "phrase first='" + phrase + "' expected '你好世界'";
      else if (!first_ok || !first_single)
        r.detail = "full-phrase commit wrong or duplicated";
      else if (!continue_ok)
        r.detail = "partial commit + continue typing failed";
      else if (!cancel_ok)
        r.detail = "cancel after partial commit left text or a commit";
      else
        r.pass = true;
      if (s) rime.api->destroy_session(s);
      r.ms = (NowUs() - case_start) / 1000.0;
      results.push_back(r);
    }

    // t12: PLAN-073 V-04 - user-dictionary learning in its own directory:
    // pick a low-frequency word repeatedly, close and reopen the engine, then
    // the learned word must rank higher. The fixed quality baseline above never
    // used this directory.
    {
      const std::string kLiXian = "\xE6\x9D\x8E\xE6\x98\xBE";  // 李显
      TestResult r{"t12_learning_persist", false, ""};
      const long long case_start = NowUs();
      const std::string learn_dir = opt.user_data_dir + "-learn";
      RemoveTreeRecursively(learn_dir);
      bool ok = CreateDirectoryA(learn_dir.c_str(), nullptr) != 0;
      std::string copy_error;
      ok = ok && CopyAutoIMEResources(opt.resources_dir, learn_dir,
                                      &copy_error) > 0;
      {
        const std::string custom = JoinPath(learn_dir, "default.custom.yaml");
        FILE* f = std::fopen(custom.c_str(), "wb");
        ok = ok && f != nullptr;
        if (f) {
          std::fprintf(f,
                       "patch:\n  schema_list:\n    - schema: %s\n"
                       "    - schema: luna_pinyin_simp\n",
                       opt.schema.c_str());
          std::fclose(f);
        }
      }
      RIME_STRUCT(RimeTraits, learn_traits);
      learn_traits.shared_data_dir = opt.shared_data_dir.c_str();
      learn_traits.user_data_dir = learn_dir.c_str();
      learn_traits.distribution_name = "AutoIME";
      learn_traits.distribution_code_name = "autoime-probe-learn";
      learn_traits.distribution_version = "0.1.0";
      learn_traits.app_name = "rime.autoime-probe-learn";
      ok = ok && rime.Restart(learn_traits);
      RimeSessionId s = ok ? rime.api->create_session() : 0;
      ok = ok && s != 0;
      int base_rank = -1;
      if (ok) {
        Rime::Page p;
        ok = rime.TypeString(s, "lixian") && rime.GetPage(s, &p);
        const int idx = ok ? rime.FindOnPage(p, kLiXian) : -1;
        base_rank = idx >= 0 ? idx + 1 : 0;
        rime.api->clear_composition(s);
      }
      int learned = 0;
      for (int i = 0; ok && i < 3; ++i) {
        rime.api->clear_composition(s);
        Rime::Page p;
        const bool typed = rime.TypeString(s, "lixian") && rime.GetPage(s, &p);
        const int idx = typed ? rime.FindOnPage(p, kLiXian) : -1;
        if (idx < 0 || idx >= static_cast<int>(p.labels.size())) {
          ok = false;
          break;
        }
        bool has = false;
        const bool picked = rime.SelectLabel(s, p.labels[idx]);
        const std::string text = rime.TakeCommit(s, &has);
        if (!picked || !has || text != kLiXian) {
          ok = false;
          break;
        }
        ++learned;
      }
      // Normal close and reopen, then read the same word again.
      ok = ok && rime.Restart(learn_traits);
      RimeSessionId s2 = ok ? rime.api->create_session() : 0;
      ok = ok && s2 != 0;
      int after_rank = -1;
      if (ok) {
        Rime::Page p;
        ok = rime.TypeString(s2, "lixian") && rime.GetPage(s2, &p);
        const int idx = ok ? rime.FindOnPage(p, kLiXian) : -1;
        after_rank = idx >= 0 ? idx + 1 : 0;
      }
      const bool userdb = GetFileAttributesA(
                              JoinPath(learn_dir, "autoime_user.userdb").c_str()) !=
                          INVALID_FILE_ATTRIBUTES;
      TRACE("t12 learned=%d base_rank=%d after_rank=%d userdb=%d", learned,
            base_rank, after_rank, userdb);
      if (!ok)
        r.detail = "engine restart/learn calls failed";
      else if (learned != 3)
        r.detail = "learned " + std::to_string(learned) + "/3 selections";
      else if (base_rank <= 0 || after_rank <= 0)
        r.detail = "target word missing before/after learning";
      else if (after_rank >= base_rank)
        r.detail = "rank did not improve (before=" +
                   std::to_string(base_rank) + " after=" +
                   std::to_string(after_rank) + ")";
      else if (!userdb)
        r.detail = "user dictionary was not created in the learning dir";
      else
        r.pass = true;
      if (s) rime.api->destroy_session(s);
      if (s2) rime.api->destroy_session(s2);
      if (!opt.keep_user_dir) RemoveTreeRecursively(learn_dir);
      r.ms = (NowUs() - case_start) / 1000.0;
      results.push_back(r);
    }
  }
  }  // end of the built-in behavioural suite (skipped by --cases-only)

  // ---------------------------------------------------------------- summary
  rime.api->destroy_session(session);
  rime.api->finalize();
  TRACE("finalize");

  if (!opt.keep_user_dir && opt.user_dir_from_temp)
    RemoveTreeRecursively(opt.user_data_dir);
  TRACE("cleanup done (user_dir_removed=%d)",
        !opt.keep_user_dir && opt.user_dir_from_temp);

  bool all_pass = true;
  for (const TestResult& r : results) {
    std::printf("RESULT %s=%s ms=%.1f%s%s\n", r.name.c_str(),
                r.pass ? "PASS" : "FAIL", r.ms,
                r.detail.empty() ? "" : " detail: ", r.detail.c_str());
    all_pass = all_pass && r.pass;
  }
  std::string tests_json;
  for (size_t i = 0; i < results.size(); ++i) {
    if (i) tests_json += ", ";
    tests_json += "\"" + results[i].name + "\": \"" +
                  (results[i].pass ? "pass" : "fail") + "\"";
  }
  char cases_json[160] = "";
  if (!opt.cases_path.empty()) {
    std::snprintf(cases_json, sizeof(cases_json),
                  ", \"cases\": {\"total\": %zu, \"pass\": %zu, "
                  "\"preferred_hits\": %zu, \"top5_hits\": %zu}",
                  cases_stats.total, cases_stats.passed,
                  cases_stats.preferred_hits, cases_stats.top5_hits);
  }
  std::printf(
      "SUMMARY {\"probe\": \"rime_probe\", \"dll\": \"%s\", "
      "\"dll_file_version\": \"%s\", \"librime_version\": \"%s\", "
      "\"probe_bits\": %d, \"schema\": \"%s\", \"schema_name\": \"%s\", "
      "\"shared_data_dir\": \"%s\", \"user_data_dir\": \"%s\", "
      "\"resources_dir\": \"%s\", \"deploy_ms\": %lld, "
      "\"tests\": {%s}%s}\n",
      JsonEscape(opt.rime_dll).c_str(),
      JsonEscape(DllFileVersion(opt.rime_dll)).c_str(),
      JsonEscape(rime_version).c_str(),
      static_cast<int>(sizeof(void*) * 8), JsonEscape(schema_id).c_str(),
      JsonEscape(schema_name).c_str(),
      JsonEscape(opt.shared_data_dir).c_str(),
      JsonEscape(opt.user_data_dir).c_str(),
      JsonEscape(opt.resources_dir).c_str(), deploy_ms,
      tests_json.c_str(), cases_json);
  // Terminate without running atexit handlers / DLL unload: rime.dll keeps
  // background threads and static state that make the CRT exit path unreliable
  // after finalize(); all engine state is fully torn down above.
  TRACE("exiting via _exit (skip CRT exit: engine static teardown unreliable)");
  _exit(all_pass ? 0 : 5);
}
