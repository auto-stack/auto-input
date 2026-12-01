// AutoInput offline profile backup and restore (PLAN-005).
//
// One self-contained file carries the whitelisted personal layers:
//   settings.ini                  input preferences (outside the rime dir)
//   custom_phrase.txt             explicit phrases
//   autoime_user_terms.dict.yaml  personal English terms
//   autoime_personal.dict.yaml    personal Chinese lexicon
//   autoime_user.userdb/*         engine learning (flat LevelDB files)
//
// A restore validates the whole archive and every layered file before it
// touches the active profile; it then publishes a staging profile with a
// journal and rolls back to the previous profile when validation or publish
// fails. Diagnostics never echo personal text: only layer names, counts and
// error kinds.
#ifndef AUTOIME_ENGINE_PROFILE_BACKUP_H_
#define AUTOIME_ENGINE_PROFILE_BACKUP_H_

#include <cstdint>
#include <string>
#include <vector>

namespace autoime {

struct ProfilePaths {
  std::string user_dir;
  // %LOCALAPPDATA%\AutoIME\settings.ini or AUTOIME_SETTINGS_FILE.
  std::string settings_file;
};

struct ProfileLayerInfo {
  std::string name;
  bool present = false;
  uint32_t files = 0;
  uint64_t bytes = 0;
  std::string sha256;  // SHA-256 over the layer's file digests (sorted)
  uint32_t records = 0;
};

struct ProfileSummary {
  std::string format;
  uint32_t version = 0;
  std::string digest;      // SHA-256 of the whole archive (lowercase hex)
  // Preview only: a confirmation token binding archive digest, canonical
  // target path and the target's stable layers. Empty when no target was
  // supplied. Not stored in the archive.
  std::string confirm;
  std::string created_at;  // UTC, "YYYY-MM-DDTHH:MM:SSZ"
  std::string source_engine;
  std::string source_schema;
  uint32_t total_files = 0;
  uint64_t total_bytes = 0;
  std::vector<ProfileLayerInfo> layers;
};

// <user_dir>.pre-restore-<utc>.aipb (a sibling, never inside the profile).
std::string DefaultProfileSnapshotPath(const std::string& user_dir);

// True when `path` resolves inside `dir`. Archive and snapshot paths must be
// outside the profile they replace, otherwise the directory swap would delete
// the very file being restored or the restore point itself.
bool ProfilePathWithin(const std::string& dir, const std::string& path);

// A digest of the target's stable layers (settings, phrases, terms, personal).
// The learning userdb is excluded because a graceful engine shutdown rewrites
// its LevelDB files; binding those would invalidate every preview taken while
// the owner was running.
bool ProfileStateDigest(const ProfilePaths& paths, std::string* digest,
                        std::string* detail);
// SHA-256 over archive digest + canonical target + stable state digest.
std::string ProfileConfirmToken(const std::string& archive_digest,
                                const std::string& user_dir,
                                const std::string& state_digest);

// Writes the archive through a sibling staging file and an atomic replace.
// The caller must guarantee no engine holds the user dictionary open.
bool WriteProfileBackup(const ProfilePaths& paths, const std::string& file,
                        ProfileSummary* summary, std::string* detail);

// Validates format, limits, every member path and every file digest. When
// `extract_dir` is non-empty the validated layers are also written below it.
bool ReadProfileBackup(const std::string& file, const std::string& extract_dir,
                       ProfileSummary* summary, std::string* detail);

// True when any whitelisted layer exists in the target profile.
bool ProfileHasData(const ProfilePaths& paths);

// Writes the current profile to `file` (same format as a backup).
bool SnapshotProfileBeforeRestore(const ProfilePaths& paths,
                                  const std::string& file,
                                  ProfileSummary* summary, std::string* detail);

// Publishes `staging_dir` (already extracted and validated) over the target.
// `settings_file` is updated only after the directory swap. On failure the
// old profile is restored and `rolled_back` is set.
bool PublishProfileRestore(const std::string& user_dir,
                           const std::string& staging_dir,
                           const ProfilePaths& paths,
                           const std::string& snapshot_file,
                           bool* rolled_back, std::string* detail);

// Called after the caller validated the published profile.
bool CommitProfileRestore(const std::string& user_dir, std::string* detail);
// Called when post-publish validation failed.
bool RollbackProfileRestore(const std::string& user_dir,
                            const ProfilePaths& paths, std::string* detail);

// True if a restore still needs to be settled before accessing the profile.
bool ProfileRestorePending(const std::string& user_dir);

// Settles a restore a previous process left between directory swaps.
bool RecoverProfileJournal(const std::string& user_dir,
                           const ProfilePaths& paths, std::string* detail);

struct ProfileProbe {
  enum Kind { kPhrase, kTerm, kPersonal };
  Kind kind = kPhrase;
  std::string code;
  std::string text;
};

// Reads the restored tables and returns at most a handful of deterministic
// recall probes (phrase code -> text, term code -> text, reading -> text).
bool CollectProfileProbes(const std::string& user_dir,
                          std::vector<ProfileProbe>* out, std::string* detail);

// Settings layer validation. Missing file means documented defaults.
bool ReadRestoredSettings(const std::string& staging_dir, bool* present,
                          std::string* bytes, std::string* detail);

}  // namespace autoime

#endif  // AUTOIME_ENGINE_PROFILE_BACKUP_H_