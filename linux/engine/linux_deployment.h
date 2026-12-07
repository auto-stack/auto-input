// AutoInput Linux - resource deployment and XDG path resolution (PLAN-021).
#ifndef AUTOIME_LINUX_DEPLOYMENT_H_
#define AUTOIME_LINUX_DEPLOYMENT_H_

#include <string>

#include "deploy_manifest.h"

namespace autoime {
namespace linux_deploy {

struct Status {
  bool ok = false;
  bool copied = false;
  bool unchanged = false;
  bool restored_backup = false;
  std::string resources_dir;
  std::string user_dir;
  std::string version;
  std::string detail;
};

class DeployLock {
 public:
  explicit DeployLock(const std::string& runtime_dir, unsigned timeout_ms = 30000);
  ~DeployLock();
  DeployLock(const DeployLock&) = delete;
  DeployLock& operator=(const DeployLock&) = delete;
  bool acquired() const { return acquired_; }
  bool busy() const { return busy_; }

 private:
  int fd_ = -1;
  bool acquired_ = false;
  bool busy_ = false;
};

std::string DefaultUserDir();
std::string DefaultRuntimeDir();
std::string ResolveResourcesDir(const std::string& exe_dir);
std::string ResolveSharedDataDir();

Status Prepare(const std::string& resources_dir, const std::string& user_dir,
               const std::string& runtime_dir = std::string());
void Commit(const std::string& user_dir);
bool Rollback(const std::string& user_dir, std::string* detail);

enum class StampState {
  kMissing = 0,
  kMatch = 1,
  kStale = 2,
};

std::string BuildStampIdentity(const std::string& user_dir,
                               const std::string& shared_data_dir,
                               const char* engine_version);
StampState CheckBuildStamp(const std::string& user_dir,
                           const std::string& shared_data_dir,
                           const char* engine_version);
bool WriteBuildStamp(const std::string& user_dir,
                     const std::string& shared_data_dir,
                     const char* engine_version);

bool EnsureDir(const std::string& path, unsigned mode = 0755);
bool RemoveTree(const std::string& path);

}  // namespace linux_deploy
}  // namespace autoime

#endif  // AUTOIME_LINUX_DEPLOYMENT_H_
