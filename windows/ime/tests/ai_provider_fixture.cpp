#include "ai_provider_fixture.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winhttp.lib")

namespace autoime {
namespace test {
namespace {

uint64_t NowMs() { return GetTickCount64(); }

std::string EscapeJson(const std::string& s) {
  static const char hex[] = "0123456789abcdef";
  std::string out;
  for (unsigned char c : s) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c < 0x20) {
      out += "\\u00";
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

std::string ExtractRequestModel(const std::string& body) {
  const std::string key = "\"model\":\"";
  const size_t p = body.find(key);
  if (p == std::string::npos) return "controlled-model";
  const size_t start = p + key.size();
  const size_t end = body.find('"', start);
  if (end == std::string::npos || end - start > 128) return "controlled-model";
  return body.substr(start, end - start);
}

void SendAll(SOCKET s, const std::string& data) {
  size_t off = 0;
  while (off < data.size()) {
    const int n = send(s, data.data() + off, static_cast<int>(data.size() - off), 0);
    if (n <= 0) break;
    off += static_cast<size_t>(n);
  }
}

bool ReadExact(SOCKET s, size_t n, std::string* out) {
  char buf[8192];
  size_t got = 0;
  while (got < n) {
    const int chunk = static_cast<int>((std::min)(sizeof(buf), n - got));
    const int r = recv(s, buf, chunk, 0);
    if (r <= 0) return false;
    out->append(buf, static_cast<size_t>(r));
    got += static_cast<size_t>(r);
  }
  return true;
}

}  // namespace

struct ControlledProvider::State {
  std::mutex mutex;
  std::condition_variable cv;
  bool stop = false;
  bool raw_mode = false;
  int status = 200;
  std::string content = "受控本地模型结果";
  std::string raw_body;
  uint32_t delay_ms = 0;
  bool close_conn = false;
  SOCKET listen_sock = INVALID_SOCKET;
  HANDLE accept_thread = nullptr;
  std::vector<SOCKET> clients;
  int active_threads = 0;
  std::vector<ProviderRequest> log;
  bool fake_aaid = false;
  std::string models_body;
  struct ClientArg { State* state; SOCKET sock; };

  void HandleClient(SOCKET client) {
    DWORD timeout = 4000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    {
      std::lock_guard<std::mutex> lock(mutex);
      clients.push_back(client);
    }
    for (;;) {
      std::string raw;
      char buf[8192];
      size_t header_end = std::string::npos;
      for (;;) {
        int r = recv(client, buf, sizeof(buf), 0);
        if (r <= 0) break;
        raw.append(buf, static_cast<size_t>(r));
        header_end = raw.find("\r\n\r\n");
        if (header_end != std::string::npos) break;
        if (raw.size() > 32768) break;
      }
      if (header_end == std::string::npos) break;
      size_t content_length = 0;
      std::string lower = raw.substr(0, header_end);
      std::transform(lower.begin(), lower.end(), lower.begin(),
                     [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      const size_t cl_pos = lower.find("content-length:");
      if (cl_pos != std::string::npos)
        content_length = static_cast<size_t>(std::strtoul(raw.c_str() + cl_pos + 15, nullptr, 10));
      if (content_length > (4u << 20)) break;
      std::string body = raw.substr(header_end + 4);
      if (body.size() < content_length) {
        std::string rest;
        if (!ReadExact(client, content_length - body.size(), &rest)) break;
        body += rest;
      } else if (body.size() > content_length) {
        body.resize(content_length);
      }
      std::string path;
      const size_t sp1 = raw.find(' ');
      if (sp1 != std::string::npos) {
        const size_t sp2 = raw.find(' ', sp1 + 1);
        if (sp2 != std::string::npos) path = raw.substr(sp1 + 1, sp2 - sp1 - 1);
      }

      {
        std::lock_guard<std::mutex> lock(mutex);
        if (stop) break;
        ProviderRequest rec{path, body, NowMs()};
        log.push_back(std::move(rec));
      }

      int st_status = 0;
      std::string st_content, st_raw_body, st_models;
      bool st_raw_mode = false, st_close_conn = false, st_fake_aaid = false;
      uint32_t st_delay_ms = 0;
      {
        std::lock_guard<std::mutex> lock(mutex);
        st_status = status;
        st_content = content;
        st_raw_body = raw_body;
        st_models = models_body;
        st_raw_mode = raw_mode;
        st_fake_aaid = fake_aaid;
        st_close_conn = close_conn;
        st_delay_ms = delay_ms;
      }
      if (st_close_conn) break;

      const bool is_chat = path.find("chat/completions") != std::string::npos;
      if (st_delay_ms > 0 && is_chat) {
        const uint64_t end = NowMs() + st_delay_ms;
        while (NowMs() < end) {
          if (stop) break;
          Sleep(20);
        }
      }
      if (stop) break;

      std::string out_body = st_raw_body;
      if (st_fake_aaid && path.find("/v1/models") != std::string::npos && !is_chat) {
        out_body = st_models.empty()
            ? "{\"models\":[{\"provider\":\"local_a\",\"model\":\"m-local\"}]}"
            : st_models;
      } else if (!st_raw_mode) {
        const std::string model = ExtractRequestModel(body);
        if (st_fake_aaid) {
          out_body = "{\"content\":\"" + EscapeJson(st_content) +
                     "\",\"model\":\"" + EscapeJson(model) +
                     "\",\"stop_reason\":\"end_turn\",\"tool_calls\":[]}";
        } else {
          out_body = "{\"id\":\"chatcmpl-controlled\",\"object\":\"chat.completion\",\"model\":\"" +
                     EscapeJson(model) + "\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\",\"content\":\"" +
                     EscapeJson(st_content) + "\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":8,\"total_tokens\":18}}";
        }
      }
      const char* reason = st_status == 200 ? "OK" : st_status == 503 ? "Service Unavailable" : "Error";
      std::string response = "HTTP/1.1 " + std::to_string(st_status) + " " + reason +
          "\r\nContent-Type: application/json\r\nContent-Length: " +
          std::to_string(out_body.size()) + "\r\nConnection: close\r\n\r\n" + out_body;
      SendAll(client, response);
      break;  // Connection: close keeps request boundaries unambiguous
    }
    shutdown(client, SD_BOTH);
    closesocket(client);
    {
      std::lock_guard<std::mutex> lock(mutex);
      clients.erase(std::remove(clients.begin(), clients.end(), client), clients.end());
      --active_threads;
    }
    cv.notify_all();
  }

  static DWORD WINAPI ClientThunk(void* param) {
    ClientArg *arg = static_cast<ClientArg*>(param);
    State* st = arg->state;
    SOCKET s = arg->sock;
    delete arg;
    st->HandleClient(s);
    return 0;
  }

  void AcceptLoop() {
    for (;;) {
      fd_set rfds;
      FD_ZERO(&rfds);
      FD_SET(listen_sock, &rfds);
      timeval tv{0, 50000};
      const int sel = select(0, &rfds, nullptr, nullptr, &tv);
      if (stop) break;
      if (sel <= 0) continue;
      SOCKET client = accept(listen_sock, nullptr, nullptr);
      if (client == INVALID_SOCKET) continue;
      HANDLE thread = nullptr;
      {
        std::lock_guard<std::mutex> lock(mutex);
        if (stop) {
          closesocket(client);
          break;
        }
        ++active_threads;
      }
      thread = CreateThread(nullptr, 0, &State::ClientThunk, new ClientArg{this, client}, 0, nullptr);
      if (!thread) {
        std::lock_guard<std::mutex> lock(mutex);
        closesocket(client);
        --active_threads;
      } else {
        CloseHandle(thread);
      }
    }
  }
};

ControlledProvider::ControlledProvider() : state_(std::make_shared<State>()) {}
ControlledProvider::~ControlledProvider() { Stop(); }

bool ControlledProvider::Start() {
  if (port_) return true;
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) { WSACleanup(); return false; }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
      listen(s, 32) != 0) {
    closesocket(s);
    WSACleanup();
    return false;
  }
  int len = sizeof(addr);
  getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
  port_ = ntohs(addr.sin_port);
  state_->listen_sock = s;
  state_->stop = false;
  HANDLE h = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
    static_cast<State*>(p)->AcceptLoop();
    return 0;
  }, state_.get(), 0, nullptr);
  if (!h) {
    closesocket(s);
    WSACleanup();
    return false;
  }
  state_->accept_thread = h;
  return true;
}

void ControlledProvider::SetCloseConnection(bool close_it) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->close_conn = close_it;
}

void ControlledProvider::Stop() {
  if (state_->listen_sock == INVALID_SOCKET && !state_->accept_thread) return;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->stop = true;
    for (SOCKET c : state_->clients) shutdown(c, SD_BOTH);
    if (state_->listen_sock != INVALID_SOCKET) {
      closesocket(state_->listen_sock);
      state_->listen_sock = INVALID_SOCKET;
    }
  }
  HANDLE h = state_->accept_thread;
  state_->accept_thread = nullptr;
  if (h) {
    WaitForSingleObject(h, 2000);
    CloseHandle(h);
  }
  {
    std::unique_lock<std::mutex> lock(state_->mutex);
    state_->cv.wait_for(lock, std::chrono::milliseconds(1500),
                        [this] { return state_->active_threads == 0; });
  }
  port_ = 0;
  WSACleanup();
}

void ControlledProvider::SetResponse(int status, const std::string& content_utf8) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->status = status;
  state_->content = content_utf8;
  state_->raw_mode = false;
  state_->close_conn = false;
}

void ControlledProvider::SetRawResponse(int status, const std::string& body) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->status = status;
  state_->raw_body = body;
  state_->raw_mode = true;
  state_->close_conn = false;
}

void ControlledProvider::SetDelayMs(uint32_t ms) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->delay_ms = ms;
}

void ControlledProvider::SetFakeAaid(bool enabled, const std::string& models_body) {
  std::lock_guard<std::mutex> lock(state_->mutex);
  state_->fake_aaid = enabled;
  state_->models_body = models_body;
}

int ControlledProvider::CountForPath(const std::string& path_part) const {
  std::lock_guard<std::mutex> lock(state_->mutex);
  int n = 0;
  for (const auto& r : state_->log)
    if (r.path.find(path_part) != std::string::npos) ++n;
  return n;
}

int ControlledProvider::count() const {
  std::lock_guard<std::mutex> lock(state_->mutex);
  return static_cast<int>(state_->log.size());
}

std::vector<ProviderRequest> ControlledProvider::requests() const {
  std::lock_guard<std::mutex> lock(state_->mutex);
  return state_->log;
}

uint16_t AllocateLoopbackPort() {
  WSADATA wsa{};
  WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  uint16_t port = 0;
  if (s != INVALID_SOCKET) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
      int len = sizeof(addr);
      getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
      port = ntohs(addr.sin_port);
    }
    closesocket(s);
  }
  WSACleanup();
  return port;
}

bool ProbeAaidStatus(const std::string& base_url, int timeout_ms) {
  std::wstring wurl(base_url.begin(), base_url.end());
  URL_COMPONENTSW uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[128]{}, path[256]{};
  uc.lpszHostName = host; uc.dwHostNameLength = ARRAYSIZE(host);
  uc.lpszUrlPath = path; uc.dwUrlPathLength = ARRAYSIZE(path);
  wurl += L"/v1/status";
  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) return false;
  HINTERNET h = WinHttpOpen(L"AutoInput-AI-Probe/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!h) return false;
  WinHttpSetTimeouts(h, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
  HINTERNET c = WinHttpConnect(h, host, uc.nPort, 0);
  bool ok = false;
  if (c) {
    HINTERNET r = WinHttpOpenRequest(c, L"GET", L"/v1/status", nullptr,
                                     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (r) {
      if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
          WinHttpReceiveResponse(r, nullptr)) {
        DWORD code = 0, sz = sizeof(code);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &sz, nullptr);
        ok = code == 200;
      }
      WinHttpCloseHandle(r);
    }
    WinHttpCloseHandle(c);
  }
  WinHttpCloseHandle(h);
  return ok;
}

AaidLaunchResult AaidProcess::Start(const std::string& aaid_exe,
                                    const std::string& config_path,
                                    const std::string& listen_addr,
                                    const std::string& log_path) {
  AaidLaunchResult out;
  Stop();
  const uint64_t t0 = NowMs();
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE log_file = CreateFileA(log_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (log_file == INVALID_HANDLE_VALUE) {
    out.error = "cannot open aaid log file";
    return out;
  }
  std::string cmd = "\"" + aaid_exe + "\" --config \"" + config_path +
                    "\" --listen " + listen_addr;
  std::vector<char> cmd_buf(cmd.begin(), cmd.end());
  cmd_buf.push_back(0);
  STARTUPINFOA si{sizeof(si)};
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = log_file;
  si.hStdError = log_file;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessA(aaid_exe.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(log_file);
  if (!ok) {
    out.error = "CreateProcess aaid failed gle=" + std::to_string(GetLastError());
    return out;
  }
  CloseHandle(pi.hThread);
  process_handle_ = pi.hProcess;
  url_ = "http://" + listen_addr;
  const uint64_t deadline = t0 + 3500;
  while (NowMs() < deadline) {
    if (ProbeAaidStatus(url_, 200)) {
      out.ok = true;
      out.ready_ms = NowMs() - t0;
      return out;
    }
    Sleep(25);
  }
  out.error = "aaid not ready within 3500ms";
  return out;
}

void AaidProcess::Stop() {
  if (!process_handle_) return;
  HANDLE h = static_cast<HANDLE>(process_handle_);
  if (WaitForSingleObject(h, 0) == WAIT_TIMEOUT) {
    TerminateProcess(h, 0);
    WaitForSingleObject(h, 2000);
  }
  CloseHandle(h);
  process_handle_ = nullptr;
}

bool AaidProcess::running() const {
  if (!process_handle_) return false;
  return WaitForSingleObject(static_cast<HANDLE>(process_handle_), 0) == WAIT_TIMEOUT;
}

AaidProcess::~AaidProcess() { Stop(); }

}  // namespace test
}  // namespace autoime
