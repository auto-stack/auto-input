// AutoIME - payload-free diagnostics implementation (PLAN-070 T-01, PLAN-021).
#include "diag.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdlib>
#include <ctime>
#include <unistd.h>
#endif

#include <cstdio>
#include <cstring>
#include <mutex>

namespace diag {
namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
std::string g_path;

std::string DefaultPath() {
#ifdef _WIN32
  wchar_t temp[MAX_PATH]{};
  if (GetTempPathW(MAX_PATH, temp) == 0) return std::string("autoime.log");
  const int n = WideCharToMultiByte(CP_UTF8, 0, temp, -1, nullptr, 0, nullptr,
                                    nullptr);
  std::string path(n > 0 ? static_cast<size_t>(n - 1) : 0, char(0));
  if (n > 0)
    WideCharToMultiByte(CP_UTF8, 0, temp, -1, &path[0], n, nullptr, nullptr);
  if (!path.empty() && path.back() != '\\' && path.back() != '/')
    path += "\\";
  return path + "autoime.log";
#else
  const char* runtime_dir = std::getenv("XDG_RUNTIME_DIR");
  std::string base = (runtime_dir && *runtime_dir) ? runtime_dir : "/tmp";
  if (!base.empty() && base.back() != '/') base += "/";
  return base + "autoime.log";
#endif
}

void WriteLine(const char* line) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_file) return;
  std::fputs(line, g_file);
  std::fputc('\n', g_file);
  std::fflush(g_file);
}

void Emit(const char* stage, const char* code, const char* extra) {
  if (!g_file || !stage || !code) return;
  char line[256];
#ifdef _WIN32
  SYSTEMTIME st{};
  GetLocalTime(&st);
  std::snprintf(line, sizeof(line),
                "%04u-%02u-%02u %02u:%02u:%02u.%03u pid=%lu stage=%s "
                "code=%s%s",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                st.wMilliseconds, static_cast<unsigned long>(GetCurrentProcessId()),
                stage, code, extra ? extra : "");
#else
  struct timespec ts{};
  clock_gettime(CLOCK_REALTIME, &ts);
  struct tm tm_now{};
  localtime_r(&ts.tv_sec, &tm_now);
  std::snprintf(line, sizeof(line),
                "%04d-%02d-%02d %02d:%02d:%02d.%03ld pid=%lu stage=%s "
                "code=%s%s",
                tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
                ts.tv_nsec / 1000000L, static_cast<unsigned long>(getpid()),
                stage, code, extra ? extra : "");
#endif
  WriteLine(line);
}

}  // namespace

void Init(const std::string& log_path) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_file) return;
  g_path = log_path.empty() ? DefaultPath() : log_path;
#ifdef _WIN32
  const int wn = MultiByteToWideChar(CP_UTF8, 0, g_path.c_str(), -1, nullptr, 0);
  std::wstring wide(wn > 0 ? static_cast<size_t>(wn) : 0, L'\0');
  if (wn > 0) MultiByteToWideChar(CP_UTF8, 0, g_path.c_str(), -1, &wide[0], wn);
  g_file = _wfopen(wide.c_str(), L"ab");
#else
  g_file = std::fopen(g_path.c_str(), "ab");
#endif
}

void Shutdown() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_file) {
    std::fclose(g_file);
    g_file = nullptr;
  }
}

void Event(const char* stage, const char* code) { Emit(stage, code, nullptr); }

void Count(const char* stage, const char* code, long long value) {
  char extra[64];
  std::snprintf(extra, sizeof(extra), " n=%lld", value);
  Emit(stage, code, extra);
}

void Failure(const char* stage, long hr) {
  char extra[64];
  std::snprintf(extra, sizeof(extra), " hr=0x%08lx",
                static_cast<unsigned long>(hr));
  Emit(stage, "fail", extra);
}

const std::string& log_path() { return g_path; }

}  // namespace diag
