// AutoInput Linux - POSIX Unix Domain Socket and flock transport (PLAN-021).
#ifndef AUTOIME_LINUX_UDS_TRANSPORT_H_
#define AUTOIME_LINUX_UDS_TRANSPORT_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "protocol.h"

namespace autoime {
namespace linux_ipc {

// Creates `runtime_dir` if missing and enforces mode 0700.
bool EnsureRuntimeDir(const std::string& runtime_dir);

// Sanitizes instance tag into a safe filename component (empty = default).
std::string SanitizeInstance(const std::string& instance);

std::string LockPath(const std::string& runtime_dir, const std::string& instance);
std::string SocketPath(const std::string& runtime_dir, const std::string& instance);

// Single-owner per-user/per-instance flock gate.
class InstanceLock {
 public:
  InstanceLock() = default;
  ~InstanceLock();
  InstanceLock(const InstanceLock&) = delete;
  InstanceLock& operator=(const InstanceLock&) = delete;

  // Returns true if lock acquired, false if already held (`*busy = true`) or error.
  bool Acquire(const std::string& lock_path, bool* busy);
  void Release();
  bool acquired() const { return fd_ >= 0; }

 private:
  int fd_ = -1;
};

bool SendFrame(int fd, const ipc::Header& header, const std::string& payload);
bool RecvFrame(int fd, ipc::Header* header, std::string* payload);

class UdsServer {
 public:
  UdsServer() = default;
  ~UdsServer();
  UdsServer(const UdsServer&) = delete;
  UdsServer& operator=(const UdsServer&) = delete;

  bool Bind(const std::string& socket_path);
  void Close();

  // Accepts connections until `stop_flag` becomes true or `idle_check()` returns true.
  // Each accepted client fd is handled synchronously or on a worker thread via `on_client`.
  void ServeLoop(std::atomic<bool>* stop_flag, int poll_ms,
                 const std::function<bool()>& idle_check,
                 const std::function<void(int client_fd)>& on_client);

 private:
  int listen_fd_ = -1;
  std::string socket_path_;
};

int ConnectSocket(const std::string& socket_path, int timeout_ms = 2000);

}  // namespace linux_ipc
}  // namespace autoime

#endif  // AUTOIME_LINUX_UDS_TRANSPORT_H_
