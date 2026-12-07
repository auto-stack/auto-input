// AutoInput Linux - POSIX Unix Domain Socket and flock transport (PLAN-021).
#include "uds_transport.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace autoime {
namespace linux_ipc {
namespace {

bool WriteAllFd(int fd, const void* buf, size_t len) {
  const char* p = static_cast<const char*>(buf);
  size_t off = 0;
  while (off < len) {
    const ssize_t n = ::send(fd, p + off, len - off, MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (n == 0) return false;
    off += static_cast<size_t>(n);
  }
  return true;
}

bool ReadAllFd(int fd, void* buf, size_t len) {
  char* p = static_cast<char*>(buf);
  size_t off = 0;
  while (off < len) {
    const ssize_t n = ::recv(fd, p + off, len - off, 0);
    if (n < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (n == 0) return false;
    off += static_cast<size_t>(n);
  }
  return true;
}

}  // namespace

bool EnsureRuntimeDir(const std::string& runtime_dir) {
  std::error_code ec;
  const std::filesystem::path p = std::filesystem::u8path(runtime_dir);
  if (!std::filesystem::is_directory(p, ec)) {
    std::filesystem::create_directories(p, ec);
    if (!std::filesystem::is_directory(p, ec)) return false;
  }
  return ::chmod(runtime_dir.c_str(), 0700) == 0;
}

std::string SanitizeInstance(const std::string& instance) {
  std::string out;
  out.reserve(instance.size());
  for (unsigned char c : instance) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('_');
    }
  }
  return out;
}

std::string LockPath(const std::string& runtime_dir, const std::string& instance) {
  const std::string safe = SanitizeInstance(instance);
  const std::string file = safe.empty() ? "engine.lock" : ("engine-" + safe + ".lock");
  if (runtime_dir.empty()) return file;
  return runtime_dir.back() == '/' ? runtime_dir + file : runtime_dir + "/" + file;
}

std::string SocketPath(const std::string& runtime_dir, const std::string& instance) {
  const std::string safe = SanitizeInstance(instance);
  const std::string file = safe.empty() ? "engine.sock" : ("engine-" + safe + ".sock");
  if (runtime_dir.empty()) return file;
  return runtime_dir.back() == '/' ? runtime_dir + file : runtime_dir + "/" + file;
}

InstanceLock::~InstanceLock() { Release(); }

bool InstanceLock::Acquire(const std::string& lock_path, bool* busy) {
  if (busy) *busy = false;
  Release();
  fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
  if (fd_ < 0) return false;
  if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
    if (busy && (errno == EWOULDBLOCK || errno == EAGAIN)) *busy = true;
    ::close(fd_);
    fd_ = -1;
    return false;
  }
  return true;
}

void InstanceLock::Release() {
  if (fd_ >= 0) {
    ::flock(fd_, LOCK_UN);
    ::close(fd_);
    fd_ = -1;
  }
}

bool SendFrame(int fd, const ipc::Header& header, const std::string& payload) {
  if (fd < 0 || payload.size() > ipc::kMaxPayload) return false;
  ipc::Header h = header;
  h.magic = ipc::kMagic;
  h.version = ipc::kProtocolVersion;
  h.payload_len = static_cast<uint32_t>(payload.size());
  h.reserved = 0;
  if (!WriteAllFd(fd, &h, sizeof(h))) return false;
  if (!payload.empty() && !WriteAllFd(fd, payload.data(), payload.size()))
    return false;
  return true;
}

bool RecvFrame(int fd, ipc::Header* header, std::string* payload) {
  if (fd < 0 || !header || !payload) return false;
  if (!ReadAllFd(fd, header, sizeof(*header))) return false;
  if (header->magic != ipc::kMagic || header->version != ipc::kProtocolVersion ||
      header->payload_len > ipc::kMaxPayload) {
    return false;
  }
  payload->resize(header->payload_len);
  if (header->payload_len > 0 &&
      !ReadAllFd(fd, &(*payload)[0], header->payload_len)) {
    return false;
  }
  return true;
}

UdsServer::~UdsServer() { Close(); }

bool UdsServer::Bind(const std::string& socket_path) {
  Close();
  struct sockaddr_un addr{};
  if (socket_path.empty() || socket_path.size() >= sizeof(addr.sun_path)) {
    return false;
  }
  ::signal(SIGPIPE, SIG_IGN);
  const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) return false;
  ::unlink(socket_path.c_str());
  addr.sun_family = AF_UNIX;
  std::memcpy(addr.sun_path, socket_path.c_str(), socket_path.size() + 1);
  if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
    ::close(fd);
    return false;
  }
  if (::chmod(socket_path.c_str(), 0600) != 0) {
    ::close(fd);
    ::unlink(socket_path.c_str());
    return false;
  }
  if (::listen(fd, 32) != 0) {
    ::close(fd);
    ::unlink(socket_path.c_str());
    return false;
  }
  listen_fd_ = fd;
  socket_path_ = socket_path;
  return true;
}

void UdsServer::Close() {
  if (listen_fd_ >= 0) {
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  if (!socket_path_.empty()) {
    ::unlink(socket_path_.c_str());
    socket_path_.clear();
  }
}

void UdsServer::ServeLoop(std::atomic<bool>* stop_flag, int poll_ms,
                          const std::function<bool()>& idle_check,
                          const std::function<void(int client_fd)>& on_client) {
  while (listen_fd_ >= 0 && (!stop_flag || !stop_flag->load())) {
    struct pollfd pfd{};
    pfd.fd = listen_fd_;
    pfd.events = POLLIN;
    const int rc = ::poll(&pfd, 1, poll_ms);
    if (rc < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (rc == 0) {
      if (idle_check && idle_check()) break;
      continue;
    }
    if (pfd.revents & POLLIN) {
      const int client_fd = ::accept(listen_fd_, nullptr, nullptr);
      if (client_fd >= 0) {
        on_client(client_fd);
      }
    }
  }
}

int ConnectSocket(const std::string& socket_path, int timeout_ms) {
  struct sockaddr_un addr{};
  if (socket_path.empty() || socket_path.size() >= sizeof(addr.sun_path)) {
    return -1;
  }
  addr.sun_family = AF_UNIX;
  std::memcpy(addr.sun_path, socket_path.c_str(), socket_path.size() + 1);

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  for (;;) {
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0) {
      return fd;
    }
    ::close(fd);
    if (std::chrono::steady_clock::now() >= deadline) return -1;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

}  // namespace linux_ipc
}  // namespace autoime
