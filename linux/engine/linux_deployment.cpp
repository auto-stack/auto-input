// AutoInput Linux - resource deployment and XDG path resolution (PLAN-021).
#include "linux_deployment.h"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include "diag.h"

namespace autoime {
namespace linux_deploy {
namespace {

namespace fs = std::filesystem;

constexpr const char* kMarker = ".autoime-resources";
constexpr const char* kPhraseMarker = ".autoime-phrase-version";
constexpr const char* kBackupDir = ".autoime-backup";
constexpr const char* kStageDir = ".autoime-staging";
constexpr const char* kBuildDir = "build";
constexpr const char* kBuildStamp = ".autoime-build-stamp";

std::string Env(const char* name) {
  const char* val = std::getenv(name);
  return val ? std::string(val) : std::string();
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  if (b[0] == '/') return b;
  if (a.back() == '/') return a + b;
  return a + "/" + b;
}

std::string Trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
    ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                   s[b - 1] == '\n'))
    --b;
  return s.substr(a, b - a);
}

bool FileExists(const std::string& path) {
  std::error_code ec;
  return fs::is_regular_file(fs::u8path(path), ec);
}

bool DirExists(const std::string& path) {
  std::error_code ec;
  return fs::is_directory(fs::u8path(path), ec);
}

bool ReadAll(const std::string& path, std::string* out) {
  std::ifstream in(fs::u8path(path), std::ios::binary | std::ios::ate);
  if (!in) return false;
  const std::streamoff sz = in.tellg();
  if (sz < 0) return false;
  out->resize(static_cast<size_t>(sz));
  if (sz > 0 && (!in.seekg(0) || !in.read(&(*out)[0], sz))) return false;
  return true;
}

bool WriteAll(const std::string& path, const std::string& data) {
  const std::string tmp = path + ".tmp." + std::to_string(::getpid());
  int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  size_t off = 0;
  bool wrote = true;
  while (off < data.size()) {
    const ssize_t n = ::write(fd, data.data() + off, data.size() - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      wrote = false;
      break;
    }
    off += static_cast<size_t>(n);
  }
  if (wrote && ::fsync(fd) != 0) wrote = false;
  if (::close(fd) != 0) wrote = false;
  if (!wrote || ::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    return false;
  }
  return true;
}

bool CopyFileOverwrite(const std::string& src, const std::string& dst) {
  std::error_code ec;
  const fs::path dst_path = fs::u8path(dst);
  if (dst_path.has_parent_path()) {
    fs::create_directories(dst_path.parent_path(), ec);
  }
  return fs::copy_file(fs::u8path(src), dst_path,
                       fs::copy_options::overwrite_existing, ec);
}

std::string CurrentPhraseVersion(const std::string& user_dir) {
  std::string phrase;
  std::string terms;
  bool any = false;
  std::string combined;
  if (ReadAll(Join(user_dir, "custom_phrase.txt"), &phrase)) {
    combined += phrase;
    any = true;
  }
  if (ReadAll(Join(user_dir, "autoime_user_terms.dict.yaml"), &terms)) {
    combined += "\n--autoime-user-terms--\n";
    combined += terms;
    any = true;
  }
  if (!any) return std::string();
  return deploy_core::PhraseVersionOf(combined);
}

}  // namespace

DeployLock::DeployLock(const std::string& runtime_dir, unsigned timeout_ms) {
  const std::string dir = runtime_dir.empty() ? DefaultRuntimeDir() : runtime_dir;
  if (!EnsureDir(dir, 0700)) return;
  const std::string lock_path = Join(dir, "deploy.lock");
  fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
  if (fd_ < 0) return;

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  for (;;) {
    if (::flock(fd_, LOCK_EX | LOCK_NB) == 0) {
      acquired_ = true;
      return;
    }
    if (errno != EWOULDBLOCK && errno != EINTR) {
      ::close(fd_);
      fd_ = -1;
      return;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      busy_ = true;
      ::close(fd_);
      fd_ = -1;
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
}

DeployLock::~DeployLock() {
  if (fd_ >= 0) {
    if (acquired_) ::flock(fd_, LOCK_UN);
    ::close(fd_);
    fd_ = -1;
  }
}

bool EnsureDir(const std::string& path, unsigned mode) {
  std::error_code ec;
  const fs::path p = fs::u8path(path);
  if (!fs::is_directory(p, ec)) {
    fs::create_directories(p, ec);
    if (!fs::is_directory(p, ec)) return false;
  }
  if (mode == 0700) {
    ::chmod(path.c_str(), 0700);
  }
  return true;
}

bool RemoveTree(const std::string& path) {
  std::error_code ec;
  fs::remove_all(fs::u8path(path), ec);
  return !fs::exists(fs::u8path(path), ec);
}

std::string DefaultUserDir() {
  std::string env = Env("AUTOIME_USER_DATA_DIR");
  if (!env.empty()) return env;
  env = Env("AUTOIME_RIME_USER_DATA_DIR");
  if (!env.empty()) return env;
  std::string data_home = Env("XDG_DATA_HOME");
  if (data_home.empty()) {
    const std::string home = Env("HOME");
    if (!home.empty()) data_home = Join(home, ".local/share");
  }
  if (data_home.empty()) return "/tmp/auto-input-rime";
  return Join(Join(data_home, "auto-input"), "rime");
}

std::string DefaultRuntimeDir() {
  const std::string env = Env("AUTOIME_RUNTIME_DIR");
  if (!env.empty()) return env;
  const std::string xdg = Env("XDG_RUNTIME_DIR");
  if (!xdg.empty()) return Join(xdg, "auto-input");
  return "/tmp/auto-input-" + std::to_string(::getuid());
}

std::string ResolveResourcesDir(const std::string& exe_dir) {
  const std::string env = Env("AUTOIME_RESOURCES_DIR");
  if (!env.empty() && DirExists(env)) return env;
#ifdef AUTOIME_DEFAULT_RESOURCES_DIR
  if (DirExists(AUTOIME_DEFAULT_RESOURCES_DIR))
    return AUTOIME_DEFAULT_RESOURCES_DIR;
#endif
  if (!exe_dir.empty()) {
    const std::string candidates[] = {
        Join(exe_dir, "../share/auto-input/resources"),
        Join(exe_dir, "resources"),
        Join(exe_dir, "../../shared/resources"),
        Join(exe_dir, "../../../shared/resources"),
    };
    for (const auto& c : candidates) {
      if (FileExists(Join(c, "autoime_pinyin.schema.yaml"))) {
        std::error_code ec;
        return fs::canonical(fs::u8path(c), ec).u8string();
      }
    }
  }
  return std::string();
}

std::string ResolveSharedDataDir() {
  const std::string env = Env("AUTOIME_RIME_SHARED_DATA_DIR");
  if (!env.empty() && DirExists(env)) return env;
#ifdef AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR
  if (DirExists(AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR))
    return AUTOIME_DEFAULT_RIME_SHARED_DATA_DIR;
#endif
  const char* candidates[] = {
      "/run/current-system/sw/share/rime-data",
      "/usr/share/rime-data",
      "/usr/local/share/rime-data",
  };
  for (const char* c : candidates) {
    if (DirExists(c)) return c;
  }
  return std::string();
}

Status Prepare(const std::string& resources_dir, const std::string& user_dir,
               const std::string& runtime_dir) {
  Status status;
  status.resources_dir = resources_dir;
  status.user_dir = user_dir;
  DeployLock lock(runtime_dir, 30000);
  if (!lock.acquired()) {
    status.detail = lock.busy() ? "deployment busy" : "deployment lock unavailable";
    return status;
  }
  std::string error;
  const deploy_core::Manifest manifest =
      deploy_core::BuildManifest(resources_dir, &error);
  if (manifest.empty()) {
    status.detail = error.empty() ? "empty resources" : error;
    diag::Event("deploy", "resources_missing");
    return status;
  }
  status.version = deploy_core::VersionString(manifest.digest);
  if (!EnsureDir(user_dir)) {
    status.detail = "cannot create user data dir";
    return status;
  }

  const std::string phrase_version = CurrentPhraseVersion(user_dir);
  const std::string marker = Join(user_dir, kMarker);
  std::string current;
  std::string phrase_marker;
  const bool phrase_marker_ok =
      ReadAll(Join(user_dir, kPhraseMarker), &phrase_marker) &&
      Trim(phrase_marker) == phrase_version;
  if (ReadAll(marker, &current) && Trim(current) == status.version &&
      phrase_marker_ok) {
    status.ok = true;
    status.unchanged = true;
    diag::Event("deploy", "unchanged");
    return status;
  }

  const std::string backup = Join(user_dir, kBackupDir);
  RemoveTree(backup);
  bool had_previous = false;
  for (const char* name : deploy_core::kManagedResources) {
    const std::string src = Join(user_dir, name);
    if (!FileExists(src)) continue;
    if (CopyFileOverwrite(src, Join(backup, name))) {
      had_previous = true;
    }
  }
  if (had_previous && FileExists(marker)) {
    CopyFileOverwrite(marker, Join(backup, kMarker));
  }
  if (FileExists(Join(user_dir, kPhraseMarker))) {
    CopyFileOverwrite(Join(user_dir, kPhraseMarker), Join(backup, kPhraseMarker));
  }

  const std::string stage = Join(user_dir, kStageDir);
  RemoveTree(stage);
  EnsureDir(stage);
  bool copied_all = true;
  for (const deploy_core::FileEntry& entry : manifest.files) {
    const std::string src = Join(resources_dir, entry.name);
    const std::string staged = Join(stage, entry.name);
    if (!CopyFileOverwrite(src, staged)) {
      status.detail = "copy failed: " + entry.name;
      copied_all = false;
      break;
    }
    std::string data;
    if (!ReadAll(staged, &data) || data.size() != entry.size ||
        deploy_core::Fnv1a64(data.data(), data.size()) != entry.hash) {
      status.detail = "hash mismatch after copy: " + entry.name;
      copied_all = false;
      break;
    }
  }
  if (copied_all) {
    for (const deploy_core::FileEntry& entry : manifest.files) {
      if (!CopyFileOverwrite(Join(stage, entry.name), Join(user_dir, entry.name))) {
        status.detail = "install failed: " + entry.name;
        copied_all = false;
        break;
      }
    }
  }
  RemoveTree(stage);

  if (!copied_all) {
    if (had_previous) {
      std::string rb_detail;
      Rollback(user_dir, &rb_detail);
      status.restored_backup = true;
    }
    return status;
  }

  // Copy user-owned templates only when absent (never overwrite user edits).
  for (const char* tmpl : deploy_core::kUserTemplates) {
    const std::string dst = Join(user_dir, tmpl);
    if (!FileExists(dst)) {
      const std::string src = Join(resources_dir, tmpl);
      if (FileExists(src)) CopyFileOverwrite(src, dst);
    }
  }

  WriteAll(marker, status.version + "\n");
  WriteAll(Join(user_dir, kPhraseMarker), CurrentPhraseVersion(user_dir) + "\n");
  status.ok = true;
  status.copied = true;
  diag::Event("deploy", "prepared");
  return status;
}

void Commit(const std::string& user_dir) {
  RemoveTree(Join(user_dir, kBackupDir));
  diag::Event("deploy", "committed");
}

bool Rollback(const std::string& user_dir, std::string* detail) {
  const std::string backup = Join(user_dir, kBackupDir);
  RemoveTree(Join(user_dir, kBuildDir));
  if (!DirExists(backup)) {
    for (const char* name : deploy_core::kManagedResources) {
      std::error_code ec;
      fs::remove(fs::u8path(Join(user_dir, name)), ec);
    }
    std::error_code ec;
    fs::remove(fs::u8path(Join(user_dir, kMarker)), ec);
    fs::remove(fs::u8path(Join(user_dir, kBuildStamp)), ec);
    if (detail) *detail = "removed failed resources (no backup)";
    diag::Event("deploy", "rollback_clean");
    return false;
  }
  bool restored = false;
  for (const char* name : deploy_core::kManagedResources) {
    const std::string src = Join(backup, name);
    if (FileExists(src) && CopyFileOverwrite(src, Join(user_dir, name))) {
      restored = true;
    }
  }
  if (FileExists(Join(backup, kMarker))) {
    CopyFileOverwrite(Join(backup, kMarker), Join(user_dir, kMarker));
  }
  if (FileExists(Join(backup, kPhraseMarker))) {
    CopyFileOverwrite(Join(backup, kPhraseMarker), Join(user_dir, kPhraseMarker));
  }
  std::error_code ec;
  fs::remove(fs::u8path(Join(user_dir, kBuildStamp)), ec);
  RemoveTree(backup);
  if (detail) *detail = restored ? "restored previous resources" : "backup empty";
  diag::Event("deploy", restored ? "rollback_restored" : "rollback_empty");
  return restored;
}

std::string BuildStampIdentity(const std::string& user_dir,
                               const std::string& shared_data_dir,
                               const char* engine_version) {
  std::string out;
  std::string val;
  if (ReadAll(Join(user_dir, kMarker), &val)) out += "res=" + Trim(val) + ";";
  out += "phrase=" + CurrentPhraseVersion(user_dir) + ";";
  out += "engine=" + std::string(engine_version ? engine_version : "") + ";";
  out += "shared=" + shared_data_dir + ";";
  std::error_code ec;
  const fs::path personal = fs::u8path(Join(user_dir, "autoime_personal.dict.yaml"));
  if (fs::is_regular_file(personal, ec)) {
    out += "personal_sz=" + std::to_string(fs::file_size(personal, ec)) + ";";
  }
  return std::to_string(deploy_core::Fnv1a64(out.data(), out.size()));
}

StampState CheckBuildStamp(const std::string& user_dir,
                           const std::string& shared_data_dir,
                           const char* engine_version) {
  std::string recorded;
  if (!ReadAll(Join(user_dir, kBuildStamp), &recorded)) {
    return StampState::kMissing;
  }
  const std::string current =
      BuildStampIdentity(user_dir, shared_data_dir, engine_version);
  return Trim(recorded) == current ? StampState::kMatch : StampState::kStale;
}

bool WriteBuildStamp(const std::string& user_dir,
                     const std::string& shared_data_dir,
                     const char* engine_version) {
  const std::string id =
      BuildStampIdentity(user_dir, shared_data_dir, engine_version);
  return WriteAll(Join(user_dir, kBuildStamp), id + "\n");
}

}  // namespace linux_deploy
}  // namespace autoime
