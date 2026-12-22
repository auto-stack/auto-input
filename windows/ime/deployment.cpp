// AutoIME - resource deployment, recovery, and phrase transactions
// implementation (PLAN-070 T-04; PLAN-072 T-03).
#include "deployment.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cctype>

#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")

#include "diag.h"

namespace deployment {
namespace {

const char* const kManaged[] = {
    "lua\\autoime_segment.lua",
    "autoime_pinyin.schema.yaml",
    "autoime_terms.schema.yaml",
    "autoime_en.schema.yaml",
    "autoime_words.schema.yaml",
    // PLAN-078 T-05: the dependency schema must be deployed so the deployer
    // compiles the personal term table; the table itself stays user-owned
    // (kUserTerms below).
    "autoime_user_terms.schema.yaml",
    // PLAN-003: same split for the personal Chinese lexicon - the schema is
    // managed, the table is user-owned (kPersonal below).
    "autoime_personal.schema.yaml",
    "autoime_terms.dict.yaml",
    "autoime_en.dict.yaml",
    "autoime_words.dict.yaml",
};
const char* const kPhrase = "custom_phrase.txt";
// PLAN-078 T-05: personal English terms. User-owned like custom_phrase.txt:
// copied only when absent, never overwritten and never part of the resource
// version hash (the manager owns the content; deployment compiles it).
const char* const kUserTerms = "autoime_user_terms.dict.yaml";
// PLAN-003: personal Chinese lexicon. User-owned like custom_phrase.txt: copied
// only when absent, never overwritten and never part of the resource version
// hash (the quick-add transaction owns the content; deployment compiles it).
const char* const kPersonal = "autoime_personal.dict.yaml";
const char* const kGrammarFile = "autoime_grammar.yaml";
const char* const kGrammarSource = ".autoime-grammar-source";
const char* const kGrammarManifest = "grammar-model.json";
const char* const kMarker = ".autoime-resources";
const char* const kPhraseMarker = ".autoime-phrase-version";
const char* const kPending = ".autoime-resources.pending";
const char* const kBackupDir = ".autoime-backup";
const char* const kStageDir = ".autoime-staging";
const char* const kBuildDir = "build";
// Phrase transaction recovery records (single transaction at a time; both live
// in the user data dir and are removed when the transaction settles).
const char* const kTxnJournal = ".autoime-phrase-txn";
const char* const kTxnBackup = ".autoime-phrase-backup";
const char* const kBuildStamp = ".autoime-build-stamp";

// ---- UTF-8 <-> UTF-16 boundary -------------------------------------------

std::wstring Wide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  if (n > 0)
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                        static_cast<int>(utf8.size()), &out[0], n);
  return out;
}

std::string Utf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  if (n > 0)
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                        static_cast<int>(wide.size()), &out[0], n, nullptr,
                        nullptr);
  return out;
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  if (b[0] == '\\' || b[0] == '/') return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
  return a + "\\" + b;
}

bool FileExists(const std::string& path) {
  const DWORD attrs = GetFileAttributesW(Wide(path).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExists(const std::string& path) {
  const DWORD attrs = GetFileAttributesW(Wide(path).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsMissing(DWORD error) {
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

bool PathMissing(const std::string& path) {
  return GetFileAttributesW(Wide(path).c_str()) == INVALID_FILE_ATTRIBUTES &&
         IsMissing(GetLastError());
}

bool DeleteIfPresent(const std::string& path) {
  return DeleteFileW(Wide(path).c_str()) != 0 || IsMissing(GetLastError());
}

bool EnsureDir(const std::string& path) {
  if (DirExists(path)) return true;
  std::error_code error;
  std::filesystem::create_directories(Wide(path), error);
  return DirExists(path);
}

bool EnsureParent(const std::string& path) {
  return EnsureDir(Utf8(std::filesystem::path(Wide(path)).parent_path().wstring()));
}

uint64_t Fnv1a(const char* data, size_t size) {
  uint64_t hash = 1469598103934665603ULL;
  for (size_t i = 0; i < size; ++i) {
    hash ^= static_cast<unsigned char>(data[i]);
    hash *= 1099511628211ULL;
  }
  return hash;
}

bool ReadAll(const std::string& path, std::string* out) {
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  out->clear();
  char buffer[4096];
  DWORD n = 0;
  BOOL read = FALSE;
  while ((read = ReadFile(h, buffer, sizeof(buffer), &n, nullptr)) && n > 0) {
    out->append(buffer, n);
  }
  CloseHandle(h);
  return read != FALSE;
}

bool WriteAll(const std::string& path, const std::string& data) {
  const std::string tmp = path + ".tmp";
  HANDLE h = CreateFileW(Wide(tmp).c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  bool wrote = true;
  size_t off = 0;
  while (off < data.size()) {
    const DWORD chunk = static_cast<DWORD>(
        data.size() - off > 65536 ? 65536 : data.size() - off);
    DWORD n = 0;
    if (!WriteFile(h, data.data() + off, chunk, &n, nullptr) || n == 0) {
      wrote = false;
      break;
    }
    off += n;
  }
  if (wrote) wrote = FlushFileBuffers(h) != 0;
  CloseHandle(h);
  if (!wrote || !MoveFileExW(Wide(tmp).c_str(), Wide(path).c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(Wide(tmp).c_str());
    return false;
  }
  return true;
}

std::string Env(const char* name) {
  wchar_t buffer[32768];
  const DWORD n = GetEnvironmentVariableW(Wide(name).c_str(), buffer,
                                          static_cast<DWORD>(32768));
  if (n == 0 || n >= 32768) return std::string();
  return Utf8(std::wstring(buffer, n));
}

std::string VersionString(uint64_t digest) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "r%016llx",
                static_cast<unsigned long long>(digest));
  return buffer;
}

std::string MarkerPath(const std::string& dir) { return Join(dir, kMarker); }
std::string PhraseMarkerPath(const std::string& dir) {
  return Join(dir, kPhraseMarker);
}
std::string PhrasePath(const std::string& dir) { return Join(dir, kPhrase); }

// PLAN-078 T-05: personal data identity covers BOTH user-owned files. The
// personal-terms table is compiled, so a changed terms file must invalidate the
// "resources unchanged" fast path exactly like custom_phrase.txt does; without
// this an added term was written but the deployed table stayed stale.
// PLAN-003 review F5: the personal lexicon (kPersonal) is deliberately NOT part
// of this identity. The save transaction redeploys in the owner and the full
// maintenance rebuilds a dictionary whose source is newer than its build
// output, so the changed table is recompiled either way; counting it here only
// forced every save through the slow path (recopy all managed files, wipe
// build/, recompile every dictionary). An edit made outside the transaction is
// picked up by the next full maintenance the same way.
std::string CurrentPhraseVersion(const std::string& user_dir) {
  std::string phrase;
  std::string terms;
  bool any = false;
  std::string combined;
  if (ReadAll(PhrasePath(user_dir), &phrase)) {
    combined += phrase;
    any = true;
  }
  if (ReadAll(Join(user_dir, kUserTerms), &terms)) {
    combined += "\n--autoime-user-terms--\n";
    combined += terms;
    any = true;
  }
  if (!any) return std::string();
  return PhraseVersionOf(combined);
}

std::string DictionaryPath(const std::string& dir, DictionarySource dictionary) {
  return dictionary == DictionarySource::kTerms ? Join(dir, kUserTerms)
                                                 : PhrasePath(dir);
}

// ---- dictionary transaction journal ------------------------------------------

// Keep the recovery material until both the source and the serving engine
// have returned to the previous phrase set. Repeating a partial recovery is safe.
bool RestoreDictionary(const std::string& user_dir, DictionarySource dictionary,
                       bool had_previous, const PhraseRecoveryHooks& recovery,
                       std::string* detail) {
  if (recovery.stop) recovery.stop();
  const std::string backup = Join(user_dir, kTxnBackup);
  const std::string source = DictionaryPath(user_dir, dictionary);
  std::string original;
  const bool restored = had_previous
                            ? ReadAll(backup, &original) && WriteAll(source, original)
                            : DeleteIfPresent(source);
  if (!restored) {
    *detail = "cannot restore the previous dictionary source";
    return false;
  }
  const std::string build = Join(user_dir, kBuildDir);
  if (!DeleteIfPresent(PhraseMarkerPath(user_dir)) || !RemoveTree(build) ||
      !PathMissing(build)) {
    *detail = "cannot discard the failed dictionary build";
    return false;
  }
  if (recovery.reload && !recovery.reload(detail)) {
    if (recovery.stop) recovery.stop();
    return false;
  }
  if (!DeleteIfPresent(Join(user_dir, kTxnJournal))) {
    *detail = "cannot clear the phrase recovery journal";
    return false;
  }
  DeleteFileW(Wide(backup).c_str());
  return true;
}

// A previous process died between publish and commit: put the old phrase file
// back (or remove the half-published one) and force a rebuild.
PhraseRecovery RecoverPending(const std::string& user_dir,
                              const PhraseRecoveryHooks& recovery,
                              std::string* detail) {
  const std::string journal = Join(user_dir, kTxnJournal);
  std::string body;
  if (!ReadAll(journal, &body)) {
    if (PathMissing(journal)) return PhraseRecovery::kNone;
    *detail = "cannot read the phrase recovery journal";
    return PhraseRecovery::kBlocked;
  }
  // A missing dictionary suffix identifies a legacy phrase journal.
  constexpr char terms_suffix[] = "dictionary=terms\n";
  const bool terms = body.size() >= sizeof(terms_suffix) - 1 &&
                     body.compare(body.size() - (sizeof(terms_suffix) - 1),
                                  sizeof(terms_suffix) - 1, terms_suffix) == 0;
  if (terms) body.resize(body.size() - (sizeof(terms_suffix) - 1));
  const bool had_previous = body == "phase=published\nhad_previous=1\n";
  if (!had_previous && body != "phase=published\nhad_previous=0\n") {
    *detail = "invalid phrase recovery journal";
    return PhraseRecovery::kBlocked;
  }
  const auto dictionary = terms ? DictionarySource::kTerms
                                : DictionarySource::kPhrases;
  if (!RestoreDictionary(user_dir, dictionary, had_previous, recovery, detail))
    return PhraseRecovery::kBlocked;
  *detail = "recovered an interrupted dictionary transaction";
  diag::Event("phrase_txn", "recovered");
  return PhraseRecovery::kRestored;
}

bool WriteJournal(const PhraseRequest& req, bool had_previous) {
  std::string body = "phase=published\n";
  body += had_previous ? "had_previous=1\n" : "had_previous=0\n";
  if (req.dictionary == DictionarySource::kTerms) body += "dictionary=terms\n";
  return WriteAll(Join(req.user_dir, kTxnJournal), body);
}

bool SourceMatches(const PhraseRequest& req, bool exists,
                   const std::string& current_bytes, std::string* detail) {
  if (req.source_missing) {
    if (exists) {
      if (detail) *detail = "dictionary source appeared after it was read";
      return false;
    }
    return true;
  }
  if (!exists) {
    if (detail) *detail = "dictionary source disappeared after it was read";
    return false;
  }
  std::string expected;
  if (!ReadAll(req.source_file, &expected)) {
    if (detail) *detail = "source snapshot unreadable";
    return false;
  }
  if (expected != current_bytes) {
    if (detail) *detail = "dictionary source changed after it was read";
    return false;
  }
  return true;
}

std::string Trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                   s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

}  // namespace

std::string PhraseVersionOf(const std::string& bytes) {
  // ACE AV byte-domain hash (python parts phrase-management.md): the manager
  // and this tool only need a stable, order-sensitive identity for reporting
  // and journaling; the source check itself compares bytes.
  long long h = 1469598103LL;
  for (unsigned char b : bytes) {
    h = (h * 1000003LL + static_cast<long long>(b)) % 2147483647LL;
  }
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%lld", h);
  return buffer;
}

bool RemoveTree(const std::string& path) {
  if (!DirExists(path)) {
    return DeleteFileW(Wide(path).c_str()) != 0 || !FileExists(path);
  }
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(Wide(Join(path, "*")).c_str(), &fd);
  if (find != INVALID_HANDLE_VALUE) {
    do {
      const std::string name = Utf8(fd.cFileName);
      if (name == "." || name == "..") continue;
      const std::string full = Join(path, name);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        RemoveTree(full);
      } else {
        SetFileAttributesW(Wide(full).c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(Wide(full).c_str());
      }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
  }
  return RemoveDirectoryW(Wide(path).c_str()) != 0;
}

DeployLock::DeployLock(unsigned timeout_ms) {
  const char* names[] = {"Local\\AutoIME.Rime.Deploy",
                         "Global\\AutoIME.Rime.Deploy"};
  for (const char* name : names) {
    handle_ = CreateMutexW(nullptr, FALSE, Wide(name).c_str());
    if (!handle_) continue;
    const DWORD wait = WaitForSingleObject(handle_, timeout_ms);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
      acquired_ = true;
      return;
    }
    if (wait == WAIT_TIMEOUT) busy_ = true;
    CloseHandle(handle_);
    handle_ = nullptr;
    if (busy_) return;  // a busy gate is not helped by the second namespace
  }
}

DeployLock::~DeployLock() {
  if (handle_) {
    if (acquired_) ReleaseMutex(handle_);
    CloseHandle(handle_);
    handle_ = nullptr;
  }
}

std::string ResolveResourcesDir(const std::string& module_dir) {
  const std::string env = Env("AUTOIME_RESOURCES_DIR");
  if (!env.empty() && DirExists(env)) return env;
  // PLAN-071 T-01: the shipped resources live in <autoime>\shared\resources;
  // the third suffix reaches it from the dev build tree (windows/ime/build).
  const char* const suffixes[] = {"\\resources", "\\..\\resources",
                                  "\\..\\..\\resources",
                                  "\\..\\..\\..\\shared\\resources"};
  for (const char* suffix : suffixes) {
    const std::string candidate = module_dir + suffix;
    if (DirExists(candidate)) return candidate;
  }
  return std::string();
}

std::string DefaultUserDir() {
  const std::string env = Env("AUTOIME_RIME_USER_DATA_DIR");
  if (!env.empty()) return env;
  return Join(Env("LOCALAPPDATA"), "AutoIME\\rime");
}

Manifest BuildManifest(const std::string& resources_dir, std::string* error) {
  Manifest manifest;
  std::string combined;
  for (const char* name : kManaged) {
    const std::string path = Join(resources_dir, name);
    std::string data;
    if (!ReadAll(path, &data)) {
      if (error) *error = std::string("missing resource: ") + name;
      return Manifest{};
    }
    FileEntry entry;
    entry.name = name;
    entry.size = data.size();
    entry.hash = Fnv1a(data.data(), data.size());
    manifest.files.push_back(entry);
    combined += name;
    combined += std::to_string(entry.size);
    combined += std::to_string(entry.hash);
  }
  manifest.digest = Fnv1a(combined.data(), combined.size());
  return manifest;
}

Status Prepare(const std::string& resources_dir, const std::string& user_dir) {
  Status status;
  status.resources_dir = resources_dir;
  status.user_dir = user_dir;
  DeployLock lock(30000);
  if (!lock.acquired()) {
    status.detail = lock.busy() ? "deployment busy" : "deployment lock unavailable";
    return status;
  }
  std::string error;
  const Manifest manifest = BuildManifest(resources_dir, &error);
  if (manifest.empty()) {
    status.detail = error.empty() ? "empty resources" : error;
    diag::Event("deploy", "resources_missing");
    return status;
  }
  std::string prev_source, prev_model;
  bool prev_enable = false;
  if (ReadAll(Join(user_dir, kGrammarSource), &prev_source)) {
    const size_t nl = prev_source.find('\n');
    if (nl != std::string::npos) {
      prev_enable = Trim(prev_source.substr(0, nl)) == "1";
      prev_model = Trim(prev_source.substr(nl + 1));
    }
  }
  const std::string e_enable = Env("AUTOIME_GRAMMAR_ENABLE");
  const std::string e_model = Env("AUTOIME_GRAMMAR_MODEL");
  bool grammar_enable = prev_enable;
  std::string model_input = prev_model;
  if (e_enable == "1" || e_enable == "0") {
    grammar_enable = (e_enable == "1");
    model_input = e_model.empty() ? prev_model : e_model;
  } else if (!e_model.empty()) {
    grammar_enable = true;
    model_input = e_model;
  }
  if (!model_input.empty()) {
    std::string abs_model = Utf8(std::filesystem::absolute(Wide(model_input))
                                     .lexically_normal().wstring());
    model_input = abs_model;
  }
  const GrammarPackStatus grammar = InspectGrammarPack(
      resources_dir, model_input, grammar_enable);
  const std::string& grammar_yaml = grammar.yaml_content;
  status.grammar_state = grammar.state_name();
  status.grammar_detail = grammar.detail;
  const std::string version_seed =
      std::to_string(manifest.digest) + "\n" + grammar_yaml;
  status.version = grammar_yaml.empty()
      ? VersionString(manifest.digest)
      : VersionString(Fnv1a(version_seed.data(), version_seed.size()));
  if (!EnsureDir(user_dir)) {
    status.detail = "cannot create user data dir";
    return status;
  }

  // Fast path requires BOTH the managed resource identity and the phrase file
  // identity to match: a phrase edit leaves the resource version untouched and
  // must still recompiled the phrase table (V-04).
  const std::string phrase_version = CurrentPhraseVersion(user_dir);
  const std::string marker = MarkerPath(user_dir);
  std::string current;
  std::string phrase_marker;
  const bool phrase_marker_ok =
      ReadAll(PhraseMarkerPath(user_dir), &phrase_marker) &&
      Trim(phrase_marker) == phrase_version;
  if (ReadAll(marker, &current) && Trim(current) == status.version &&
      phrase_marker_ok) {
    status.ok = true;
    status.unchanged = true;
    diag::Event("deploy", "unchanged");
    return status;
  }

  // Back up the current set before replacing anything.
  const std::string backup = Join(user_dir, kBackupDir);
  RemoveTree(backup);
  bool had_previous = false;
  for (const char* name : kManaged) {
    const std::string src = Join(user_dir, name);
    if (!FileExists(src)) continue;
    const std::string dest = Join(backup, name);
    if (EnsureParent(dest) && CopyFileW(Wide(src).c_str(), Wide(dest).c_str(), FALSE)) {
      had_previous = true;
    }
  }
  if (had_previous && FileExists(marker))
    CopyFileW(Wide(marker).c_str(), Wide(Join(backup, kMarker)).c_str(), FALSE);
  if (FileExists(PhraseMarkerPath(user_dir)))
    CopyFileW(Wide(PhraseMarkerPath(user_dir)).c_str(),
              Wide(Join(backup, kPhraseMarker)).c_str(), FALSE);
  if (FileExists(Join(user_dir, kGrammarFile)))
    CopyFileW(Wide(Join(user_dir, kGrammarFile)).c_str(),
              Wide(Join(backup, kGrammarFile)).c_str(), FALSE);
  if (FileExists(Join(user_dir, kGrammarSource)))
    CopyFileW(Wide(Join(user_dir, kGrammarSource)).c_str(),
              Wide(Join(backup, kGrammarSource)).c_str(), FALSE);

  // Stage the new files, verify their hashes, then move them into place.
  const std::string stage = Join(user_dir, kStageDir);
  RemoveTree(stage);
  EnsureDir(stage);
  bool copied_all = true;
  for (const FileEntry& entry : manifest.files) {
    const std::string src = Join(resources_dir, entry.name);
    const std::string staged = Join(stage, entry.name);
    if (!EnsureParent(staged) || !CopyFileW(Wide(src).c_str(), Wide(staged).c_str(), FALSE)) {
      status.detail = "copy failed: " + entry.name;
      copied_all = false;
      break;
    }
    std::string data;
    if (!ReadAll(staged, &data) || data.size() != entry.size ||
        Fnv1a(data.data(), data.size()) != entry.hash) {
      status.detail = "hash mismatch after copy: " + entry.name;
      copied_all = false;
      break;
    }
  }
  if (copied_all) {
    for (const FileEntry& entry : manifest.files) {
      const std::string dest = Join(user_dir, entry.name);
      if (!EnsureParent(dest) || !MoveFileExW(Wide(Join(stage, entry.name)).c_str(),
                       Wide(dest).c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        status.detail = "install failed: " + entry.name;
        copied_all = false;
        break;
      }
    }
  }
  if (copied_all) {
    if (!grammar_yaml.empty()) {
      const std::string staged_g = Join(stage, kGrammarFile);
      if (!WriteAll(staged_g, grammar_yaml) ||
          !MoveFileExW(Wide(staged_g).c_str(),
                       Wide(Join(user_dir, kGrammarFile)).c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        status.detail = "install failed: " + std::string(kGrammarFile);
        copied_all = false;
      }
    } else {
      DeleteIfPresent(Join(user_dir, kGrammarFile));
    }
  }
  if (copied_all) {
    const std::string desired_source =
        std::string(grammar_enable ? "1\n" : "0\n") + model_input + "\n";
    const std::string staged_s = Join(stage, kGrammarSource);
    if (!WriteAll(staged_s, desired_source) ||
        !MoveFileExW(Wide(staged_s).c_str(),
                     Wide(Join(user_dir, kGrammarSource)).c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
      status.detail = "install failed: grammar source";
      copied_all = false;
    }
  }
  RemoveTree(stage);
  if (!copied_all) {
    // Leave the marker untouched so the previous version stays authoritative.
    diag::Event("deploy", "prepare_failed");
    return status;
  }
  // The compiled output belongs to the previous source set; drop it so the
  // next initialization recompiles. Otherwise a stale build directory can mask
  // a broken schema file and defeat the last-known-good rollback.
  RemoveTree(Join(user_dir, kBuildDir));
  if (!FileExists(Join(user_dir, kPhrase))) {
    CopyFileW(Wide(Join(resources_dir, kPhrase)).c_str(),
              Wide(Join(user_dir, kPhrase)).c_str(), FALSE);
  }
  if (!FileExists(Join(user_dir, kUserTerms))) {
    CopyFileW(Wide(Join(resources_dir, kUserTerms)).c_str(),
              Wide(Join(user_dir, kUserTerms)).c_str(), FALSE);
  }
  if (!FileExists(Join(user_dir, kPersonal))) {
    CopyFileW(Wide(Join(resources_dir, kPersonal)).c_str(),
              Wide(Join(user_dir, kPersonal)).c_str(), FALSE);
  }
  // The pending marker carries the phrase identity this prepare observed;
  // Commit promotes it only after the engine validated the new set.
  std::string pending = status.version + "\n";
  pending += CurrentPhraseVersion(user_dir);
  pending += "\n";
  if (!WriteAll(Join(user_dir, kPending), pending)) {
    status.detail = "cannot write pending marker";
    diag::Event("deploy", "marker_failed");
    return status;
  }
  status.ok = true;
  status.copied = true;
  diag::Event("deploy", "prepared");
  return status;
}

void Commit(const std::string& user_dir) {
  DeployLock lock(30000);
  const std::string pending = Join(user_dir, kPending);
  std::string body;
  if (FileExists(pending) && ReadAll(pending, &body)) {
    // Pending layout: "<resources version>\n<phrase version>\n"
    const size_t first = body.find('\n');
    if (first != std::string::npos) {
      const std::string resources = Trim(body.substr(0, first));
      const std::string phrase = Trim(body.substr(first + 1));
      WriteAll(MarkerPath(user_dir), resources + "\n");
      WriteAll(PhraseMarkerPath(user_dir), phrase + "\n");
    } else {
      WriteAll(MarkerPath(user_dir), Trim(body) + "\n");
    }
    DeleteFileW(Wide(pending).c_str());
  }
  RemoveTree(Join(user_dir, kBackupDir));
}

bool Rollback(const std::string& user_dir, std::string* detail) {
  DeployLock lock(30000);
  const std::string backup = Join(user_dir, kBackupDir);
  const std::string marker = MarkerPath(user_dir);
  bool restored = false;
  if (DirExists(backup) && FileExists(Join(backup, kMarker))) {
    for (const char* name : kManaged) {
      const std::string src = Join(backup, name);
      const std::string dest = Join(user_dir, name);
      if (FileExists(src) && EnsureParent(dest))
        CopyFileW(Wide(src).c_str(), Wide(dest).c_str(), FALSE);
    }
    CopyFileW(Wide(Join(backup, kMarker)).c_str(), Wide(marker).c_str(), FALSE);
    if (FileExists(Join(backup, kPhraseMarker))) {
      CopyFileW(Wide(Join(backup, kPhraseMarker)).c_str(),
                Wide(PhraseMarkerPath(user_dir)).c_str(), FALSE);
    }
    if (FileExists(Join(backup, kGrammarFile))) {
      CopyFileW(Wide(Join(backup, kGrammarFile)).c_str(),
                Wide(Join(user_dir, kGrammarFile)).c_str(), FALSE);
    } else {
      DeleteIfPresent(Join(user_dir, kGrammarFile));
    }
    if (FileExists(Join(backup, kGrammarSource))) {
      CopyFileW(Wide(Join(backup, kGrammarSource)).c_str(),
                Wide(Join(user_dir, kGrammarSource)).c_str(), FALSE);
    } else {
      DeleteIfPresent(Join(user_dir, kGrammarSource));
    }
    restored = true;
  } else {
    DeleteIfPresent(Join(user_dir, kGrammarFile));
    DeleteIfPresent(Join(user_dir, kGrammarSource));
    for (const char* name : kManaged)
      DeleteFileW(Wide(Join(user_dir, name)).c_str());
    DeleteFileW(Wide(marker).c_str());
    DeleteFileW(Wide(PhraseMarkerPath(user_dir)).c_str());
  }
  DeleteFileW(Wide(Join(user_dir, kPending)).c_str());
  RemoveTree(backup);
  RemoveTree(Join(user_dir, kStageDir));
  // Drop only AutoIME's own compile output so the retry rebuilds from the
  // restored sources; the Luna/stroke artifacts and shared dictionary tables
  // stay valid and are reused (recovery time budget).
  const std::string build = Join(user_dir, kBuildDir);
  const char* const stale[] = {
      "autoime_pinyin.schema.yaml", "autoime_pinyin.prism.bin",
      "autoime_pinyin.table.bin",   "autoime_terms.table.bin",
      "autoime_terms.prism.bin",    "autoime_terms.reverse.bin",
      "autoime_en.table.bin",       "autoime_en.reverse.bin",
      "autoime_personal.table.bin", "autoime_personal.prism.bin",
      "autoime_personal.reverse.bin",
  };
  for (const char* name : stale) DeleteFileW(Wide(Join(build, name)).c_str());
  if (detail)
    *detail = restored ? "restored last known-good resources"
                       : "no previous resources; primary schema disabled";
  diag::Event("deploy", restored ? "rolled_back" : "rolled_back_empty");
  return restored;
}

// Public recovery entry: any next deployment (phrase transaction or the plain
// maintenance command) settles a transaction a previous process left pending.
PhraseRecovery RecoverPendingPhrase(const std::string& user_dir,
                                    std::string* detail,
                                    const PhraseRecoveryHooks& recovery) {
  DeployLock lock(30000);
  if (!lock.acquired()) {
    *detail = "phrase recovery is busy";
    return PhraseRecovery::kBlocked;
  }
  return RecoverPending(user_dir, recovery, detail);
}

bool ReadPhraseRequest(const std::string& request_path, PhraseRequest* out,
                       std::string* error) {
  std::string body;
  if (!ReadAll(request_path, &body)) {
    if (error) *error = "request file unreadable";
    return false;
  }
  size_t pos = 0;
  while (pos <= body.size()) {
    const size_t nl = body.find('\n', pos);
    const std::string line =
        Trim(body.substr(pos, nl == std::string::npos ? std::string::npos
                                                     : nl - pos));
    if (!line.empty() && line[0] != '#') {
      const size_t eq = line.find('=');
      if (eq == std::string::npos) {
        if (error) *error = "malformed request line";
        return false;
      }
      const std::string key = Trim(line.substr(0, eq));
      const std::string value = line.substr(eq + 1);
      if (key == "user") out->user_dir = value;
      else if (key == "dictionary") {
        if (value != "terms") {
          if (error) *error = "unknown dictionary source";
          return false;
        }
        out->dictionary = DictionarySource::kTerms;
      } else if (key == "source") out->source_file = value;
      else if (key == "source_missing") out->source_missing = value == "1";
      else if (key == "check_only") out->check_only = value == "1";
      else if (key == "staged") out->staged_file = value;
      else if (key == "verify") out->verify_file = value;
      else if (key == "timeout_ms") out->lock_timeout_ms = static_cast<unsigned>(std::atoi(value.c_str()));
    }
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  if (out->user_dir.empty() || (!out->check_only && out->staged_file.empty())) {
    if (error) *error = "request missing user/staged";
    return false;
  }
  if (out->lock_timeout_ms > 30000) out->lock_timeout_ms = 30000;
  return true;
}

PhraseResult ApplyPhraseFile(const PhraseRequest& req,
                             const std::function<bool(std::string*)>& maintain,
                             const PhraseRecoveryHooks& recovery) {
  PhraseResult result;
  if (!req.check_only && !EnsureDir(req.user_dir)) {
    result.code = 4;
    result.detail = "cannot create user data dir";
    return result;
  }
  std::string staged;
  if (!req.check_only) {
    if (!ReadAll(req.staged_file, &staged)) {
      result.code = 4;
      result.detail = "staged dictionary source unreadable";
      return result;
    }
    result.after_version = PhraseVersionOf(staged);
  }

  DeployLock lock(req.lock_timeout_ms);
  if (!lock.acquired()) {
    if (lock.busy()) {
      result.code = 7;
      result.busy = true;
      result.detail = "deployment busy; retry";
      return result;
    }
    result.code = 4;
    result.detail = "deployment lock unavailable";
    return result;
  }

  // Recover a crashed predecessor first; its old version is authoritative.
  std::string recovered_detail;
  const PhraseRecovery pending = RecoverPending(req.user_dir, recovery,
                                                  &recovered_detail);
  if (pending == PhraseRecovery::kBlocked) {
    result.code = 4;
    result.detail = recovered_detail;
    return result;
  }
  if (pending == PhraseRecovery::kRestored) {
    result.recovered = true;
    result.detail = recovered_detail;
  } else if (FileExists(Join(req.user_dir, kTxnBackup))) {
    // R-07 repair: a backup without a journal can only be debris from a
    // process that died before journaling; it must not leak into later runs.
    DeleteFileW(Wide(Join(req.user_dir, kTxnBackup)).c_str());
    diag::Event("phrase_txn", "orphan_backup_cleaned");
  }

  std::string current_bytes;
  const std::string source = DictionaryPath(req.user_dir, req.dictionary);
  const bool exists = ReadAll(source, &current_bytes);
  if (!exists && !PathMissing(source)) {
    result.code = 4;
    result.detail = "cannot read the current dictionary source";
    return result;
  }
  result.before_version = exists ? PhraseVersionOf(current_bytes) : std::string();
  if (!SourceMatches(req, exists, current_bytes, &result.detail)) {
    result.code = 5;
    result.conflict = true;
    result.detail += "; re-read the dictionary source and retry";
    diag::Event("phrase_txn", "conflict");
    return result;
  }
  if (req.check_only) {
    result.after_version = result.before_version;
    return result;
  }

  const std::string backup = Join(req.user_dir, kTxnBackup);
  const std::string journal = Join(req.user_dir, kTxnJournal);
  if (exists) {
    if (!WriteAll(backup, current_bytes)) {
      result.code = 4;
      result.detail = "cannot back up dictionary source";
      return result;
    }
  } else {
    DeleteFileW(Wide(backup).c_str());
  }
  if (!WriteJournal(req, exists)) {
    DeleteFileW(Wide(backup).c_str());
    result.code = 4;
    result.detail = "cannot write transaction journal";
    return result;
  }
  // R-07 repair: the seam sits AFTER the journal so the covered state is
  // "journal written, not yet published" (a later recovery must restore the
  // previous file and clear journal+backup).
  if (Env("AUTOIME_TEST_CRASH_AFTER_JOURNAL") == "1") {
    std::_Exit(98);
  }
  // Request files may be on another volume. WriteAll atomically publishes a
  // sibling of the source while the profile and deployment gates are held.
  if (!WriteAll(source, staged)) {
    if (DeleteIfPresent(journal)) DeleteFileW(Wide(backup).c_str());
    result.code = 4;
    result.detail = "cannot publish staged dictionary source";
    return result;
  }
  diag::Event("phrase_txn", "published");

  // Test-only crash seams (PLAN-072 V-06): simulate a process death at the two
  // recovery-relevant points. Never set by the product.
  if (Env("AUTOIME_TEST_CRASH_AFTER_PUBLISH") == "1") {
    std::_Exit(99);
  }

  std::string maintain_error;
  bool maintained = maintain(&maintain_error);
  if (maintained) {
    std::string readback;
    maintained = ReadAll(source, &readback) && readback == staged;
    if (!maintained) maintain_error = "dictionary source readback failed";
  }
  if (!maintained || !DeleteIfPresent(journal)) {
    if (maintained) maintain_error = "cannot commit the phrase journal";
    if (RestoreDictionary(req.user_dir, req.dictionary, exists, recovery,
                          &result.detail)) {
      result.code = 6;
      result.rolled_back = true;
      result.detail = maintain_error.empty() ? "deployment failed" : maintain_error;
      diag::Event("phrase_txn", "rolled_back");
    } else {
      result.code = 4;
      diag::Event("phrase_txn", "rollback_pending");
    }
    return result;
  }

  // The maintenance step validated the engine with the new phrase set (and
  // wrote the phrase marker through Commit); settle the transaction.
  DeleteFileW(Wide(backup).c_str());
  DeleteFileW(Wide(req.verify_file).c_str());
  result.code = 0;
  if (result.detail.empty()) result.detail = "applied";
  diag::Event("phrase_txn", "committed");
  return result;
}

bool CleanupLegacyLog(std::string* path) {
  wchar_t temp[MAX_PATH]{};
  const DWORD n = GetTempPathW(MAX_PATH, temp);
  if (n == 0) return false;
  const std::string legacy = Utf8(std::wstring(temp, n)) + "autoime-ime.log";
  if (path) *path = legacy;
  if (!FileExists(legacy)) return false;
  return DeleteFileW(Wide(legacy).c_str()) != 0;
}

// ---- build stamp (PLAN-003 review F5, second round) ------------------------
//
// A full maintenance on an intact build costs 0.5-0.6 s even when nothing
// changed (librime rebuilds every prism). The stamp records the identity of
// every input the compiled output depends on; when it matches, the engine
// starts with a non-full maintenance (a few ms) instead. Anything else - an
// upgraded install, an edited table, new shared data, a missing build output,
// another librime - makes it differ and the full maintenance runs as before.
// The stamp lives in build/, so wiping the build directory drops it too.

namespace {

void AppendFileIdentity(std::string* out, const char* tag,
                        const std::string& base, const std::string& path) {
  *out += tag;
  *out += '\t';
  *out += path.size() > base.size() ? path.substr(base.size() + 1) : path;
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (GetFileAttributesExW(Wide(path).c_str(), GetFileExInfoStandard, &fad)) {
    ULARGE_INTEGER size{}, time{};
    size.HighPart = fad.nFileSizeHigh;
    size.LowPart = fad.nFileSizeLow;
    time.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    time.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    *out += "\t" + std::to_string(size.QuadPart) + "\t" +
            std::to_string(time.QuadPart);
  } else {
    *out += "\tabsent";
  }
  *out += '\n';
}

// Top-level "*.yaml" of the user dir except the two librime rewrites on
// every start: the schema, patch and dictionary sources a user may edit.
void AppendUserSources(std::string* out, const std::string& user_dir) {
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(Wide(Join(user_dir, "*.yaml")).c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return;
  std::vector<std::string> names;
  do {
    const std::string name = Utf8(fd.cFileName);
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    if (name == "installation.yaml" || name == "user.yaml") continue;
    names.push_back(name);
  } while (FindNextFileW(find, &fd));
  FindClose(find);
  std::sort(names.begin(), names.end());
  for (const std::string& name : names)
    AppendFileIdentity(out, "user", user_dir, Join(user_dir, name));
}

void AppendDirListing(std::string* out, const char* tag,
                      const std::string& base, const std::string& dir,
                      bool recursive) {
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(Wide(Join(dir, "*")).c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) {
    *out += std::string(tag) + "\tmissing-dir\n";
    return;
  }
  std::vector<std::string> names;
  do {
    const std::string name = Utf8(fd.cFileName);
    if (name == "." || name == "..") continue;
    if (name == kBuildStamp) continue;
    if (!recursive || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
      names.push_back(name);
    else
      AppendDirListing(out, tag, base, Join(dir, name), true);
  } while (FindNextFileW(find, &fd));
  FindClose(find);
  std::sort(names.begin(), names.end());
  for (const std::string& name : names)
    AppendFileIdentity(out, tag, base, Join(dir, name));
}

}  // namespace

namespace {

bool JsonSpan(const std::string& text, const std::string& key, size_t* begin,
              size_t* end) {
  const std::string needle = "\"" + key + "\"";
  size_t pos = text.find(needle);
  if (pos == std::string::npos) return false;
  pos = text.find(':', pos + needle.size());
  if (pos == std::string::npos) return false;
  ++pos;
  while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' ||
                               text[pos] == '\r' || text[pos] == '\n')) ++pos;
  *begin = pos;
  if (pos >= text.size()) return false;
  if (text[pos] == '"') {
    for (size_t j = pos + 1; j < text.size(); ++j) {
      if (text[j] == '\\') { ++j; continue; }
      if (text[j] == '"') { *end = j + 1; return true; }
    }
    return false;
  }
  size_t j = pos;
  while (j < text.size() && text[j] != ',' && text[j] != '}' &&
         text[j] != '\n' && text[j] != '\r') ++j;
  while (j > pos && (text[j - 1] == ' ' || text[j - 1] == '\t')) --j;
  *end = j;
  return j > pos;
}

bool JsonString(const std::string& text, const std::string& key,
                std::string* out) {
  size_t b = 0, e = 0;
  if (!JsonSpan(text, key, &b, &e) || text[b] != '"' || e - b < 2) return false;
  const std::string raw = text.substr(b + 1, e - b - 2);
  if (raw.find('\\') != std::string::npos) return false;
  *out = raw;
  return true;
}

bool JsonNumberToken(const std::string& text, const std::string& key,
                     std::string* token, bool integer_only) {
  size_t b = 0, e = 0;
  if (!JsonSpan(text, key, &b, &e)) return false;
  const std::string t = text.substr(b, e - b);
  if (t.empty()) return false;
  bool dot = false;
  for (size_t i = 0; i < t.size(); ++i) {
    const char c = t[i];
    if (c == '-' && i == 0) continue;
    if (c >= '0' && c <= '9') continue;
    if (!integer_only && c == '.' && !dot && i + 1 < t.size()) {
      dot = true;
      continue;
    }
    return false;
  }
  *token = t;
  return true;
}

std::string VerifyModelFile(const std::string& path, uint64_t expected_bytes,
                            std::string* reason) {
  HANDLE fh = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (fh == INVALID_HANDLE_VALUE) {
    *reason = (GetLastError() == ERROR_FILE_NOT_FOUND ||
               GetLastError() == ERROR_PATH_NOT_FOUND) ? "missing" : "open-failed";
    return std::string();
  }
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(fh, &size) ||
      size.QuadPart < static_cast<LONGLONG>(sizeof("Rime::Grammar/1.0") - 1) ||
      static_cast<uint64_t>(size.QuadPart) != expected_bytes) {
    CloseHandle(fh);
    *reason = "model-size-mismatch";
    return std::string();
  }
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  ULONG obj_len = 0, copied = 0;
  bool good = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(
      &alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0));
  if (good) {
    good = BCRYPT_SUCCESS(BCryptGetProperty(
        alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len),
        sizeof(obj_len), &copied, 0)) && obj_len > 0;
  }
  std::vector<unsigned char> obj(obj_len), digest(32);
  if (good) {
    good = BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, obj.data(), obj_len,
                                          nullptr, 0, 0));
  }
  std::vector<char> buf(4 * 1024 * 1024);
  bool first = true;
  uint64_t total = 0;
  while (good) {
    DWORD n = 0;
    if (!ReadFile(fh, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) {
      good = false;
      if (reason->empty()) *reason = "read-failed";
      break;
    }
    if (n == 0) break;
    if (first) {
      first = false;
      if (n < sizeof("Rime::Grammar/1.0") - 1 ||
          std::memcmp(buf.data(), "Rime::Grammar/1.0",
                      sizeof("Rime::Grammar/1.0") - 1) != 0) {
        good = false;
        *reason = "model-format-mismatch";
        break;
      }
    }
    total += n;
    if (!BCRYPT_SUCCESS(BCryptHashData(hash,
        reinterpret_cast<PUCHAR>(buf.data()), n, 0))) {
      good = false;
      break;
    }
  }
  if (good && (total != expected_bytes ||
               !BCRYPT_SUCCESS(BCryptFinishHash(hash, digest.data(), 32, 0)))) {
    good = false;
    *reason = "model-size-mismatch";
  }
  if (hash) BCryptDestroyHash(hash);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  CloseHandle(fh);
  if (!good) {
    if (reason->empty()) *reason = "model-hash-failed";
    return std::string();
  }
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(64);
  for (unsigned char b : digest) {
    out.push_back(hex[b >> 4]);
    out.push_back(hex[b & 15]);
  }
  return out;
}

}  // namespace

GrammarPackStatus InspectGrammarPack(const std::string& resources_dir,
                                     const std::string& model_path,
                                     bool enable_requested) {
  GrammarPackStatus result;
  if (!enable_requested || model_path.empty()) {
    result.detail = model_path.empty() ? "not-configured" : "disabled";
    return result;
  }
  std::string manifest;
  if (!ReadAll(Join(resources_dir, kGrammarManifest), &manifest)) {
    result.state = GrammarPackState::kUnsupported;
    result.detail = "manifest-missing";
    return result;
  }
  std::string language, file_name, expected_sha;
  std::string bytes_token, tok_max, tok_min, tok_cp, tok_ncp, tok_wcp, tok_rp;
  if (!JsonString(manifest, "language", &language) || language.empty() ||
      !JsonString(manifest, "file_name", &file_name) || file_name.size() < 6 ||
      file_name.compare(file_name.size() - 5, 5, ".gram") != 0 ||
      file_name.find_first_of("/\\") != std::string::npos ||
      !JsonString(manifest, "sha256", &expected_sha) || expected_sha.size() != 64 ||
      !JsonNumberToken(manifest, "bytes", &bytes_token, true) ||
      !JsonNumberToken(manifest, "collocation_max_length", &tok_max, true) ||
      !JsonNumberToken(manifest, "collocation_min_length", &tok_min, true) ||
      !JsonNumberToken(manifest, "collocation_penalty", &tok_cp, false) ||
      !JsonNumberToken(manifest, "non_collocation_penalty", &tok_ncp, false) ||
      !JsonNumberToken(manifest, "weak_collocation_penalty", &tok_wcp, false) ||
      !JsonNumberToken(manifest, "rear_penalty", &tok_rp, false)) {
    result.state = GrammarPackState::kUnsupported;
    result.detail = "manifest-invalid";
    return result;
  }
  const uint64_t expected_bytes =
      std::strtoull(bytes_token.c_str(), nullptr, 10);
  const std::string resolved =
      DirExists(model_path) ? Join(model_path, file_name) : model_path;
  result.model_path = resolved;
  std::string reason;
  const std::string actual_sha = VerifyModelFile(resolved, expected_bytes, &reason);
  if (reason == "missing") {
    result.state = GrammarPackState::kMissing;
    result.detail = reason;
    return result;
  }
  if (actual_sha.empty()) {
    result.state = GrammarPackState::kCorrupt;
    result.detail = reason.empty() ? "model-hash-failed" : reason;
    return result;
  }
  for (char& c : expected_sha)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  if (actual_sha != expected_sha) {
    result.state = GrammarPackState::kCorrupt;
    result.detail = "model-sha256-mismatch";
    return result;
  }
  std::string abs_u8 = Utf8(std::filesystem::absolute(Wide(resolved))
                                .lexically_normal().wstring());
  std::replace(abs_u8.begin(), abs_u8.end(), '\\', '/');
  std::string stem = abs_u8;
  if (stem.size() >= 5) {
    std::string tail = stem.substr(stem.size() - 5);
    for (char& c : tail)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (tail == ".gram") stem.resize(stem.size() - 5);
  }
  std::string yaml =
      "# Managed by AutoInput deployment (PLAN-024); do not edit.\n";
  yaml += "language: \"" + stem + "\"\n";
  yaml += "collocation_max_length: " + tok_max + "\n";
  yaml += "collocation_min_length: " + tok_min + "\n";
  yaml += "collocation_penalty: " + tok_cp + "\n";
  yaml += "non_collocation_penalty: " + tok_ncp + "\n";
  yaml += "weak_collocation_penalty: " + tok_wcp + "\n";
  yaml += "rear_penalty: " + tok_rp + "\n";
  result.yaml_content = yaml;
  result.state = GrammarPackState::kReady;
  result.detail = "verified";
  return result;
}

std::string BuildStampIdentity(const std::string& user_dir,
                               const std::string& shared_data_dir,
                               const char* engine_version) {
  std::string out;
  std::string body;
  out += "resources\t";
  out += ReadAll(MarkerPath(user_dir), &body) ? Trim(body) : std::string("none");
  out += "\nphrase\t";
  out += ReadAll(PhraseMarkerPath(user_dir), &body) ? Trim(body)
                                                   : std::string("none");
  out += "\n";
  AppendFileIdentity(&out, "user", user_dir, Join(user_dir, kPersonal));
  AppendUserSources(&out, user_dir);
  out += std::string("engine\t") + (engine_version ? engine_version : "") + "\n";
  if (shared_data_dir.empty()) {
    out += "shared\tnone\n";
  } else {
    AppendDirListing(&out, "shared", shared_data_dir, shared_data_dir, true);
  }
  AppendDirListing(&out, "build", Join(user_dir, kBuildDir),
                   Join(user_dir, kBuildDir), false);
  return out;
}

StampState CheckBuildStamp(const std::string& user_dir,
                           const std::string& shared_data_dir,
                           const char* engine_version) {
  std::string stored;
  if (!ReadAll(Join(Join(user_dir, kBuildDir), kBuildStamp), &stored)) {
    diag::Event("deploy", "stamp_missing");
    return kStampMissing;
  }
  const bool same = stored == BuildStampIdentity(user_dir, shared_data_dir,
                                                 engine_version);
  diag::Event("deploy", same ? "stamp_match" : "stamp_stale");
  return same ? kStampMatch : kStampStale;
}

bool BuildStampMatches(const std::string& user_dir,
                       const std::string& shared_data_dir,
                       const char* engine_version) {
  return CheckBuildStamp(user_dir, shared_data_dir, engine_version) == kStampMatch;
}

bool WriteBuildStamp(const std::string& user_dir,
                     const std::string& shared_data_dir,
                     const char* engine_version) {
  return WriteAll(Join(Join(user_dir, kBuildDir), kBuildStamp),
                  BuildStampIdentity(user_dir, shared_data_dir,
                                      engine_version));
}

}  // namespace deployment
