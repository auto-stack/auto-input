// AutoInput Linux - CLI deployment tool (PLAN-021).
#include <cstdio>
#include <filesystem>
#include <string>

#include "engine_client.h"
#include "linux_deployment.h"
#include "linux_rime_engine.h"

namespace linux_engine = autoime::linux_engine;
namespace linux_deploy = autoime::linux_deploy;

namespace {

std::string ExeDir(const char* argv0) {
  std::error_code ec;
  const auto p = std::filesystem::canonical("/proc/self/exe", ec);
  if (!ec && p.has_parent_path()) return p.parent_path().u8string();
  if (argv0) {
    const auto a = std::filesystem::u8path(argv0);
    if (a.has_parent_path()) return a.parent_path().u8string();
  }
  return {};
}

}  // namespace

int main(int argc, char** argv) {
  std::string resources_dir;
  std::string user_dir;
  std::string shared_dir;
  std::string runtime_dir;
  std::string instance;
  bool force_local = false;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](std::string* dst) -> bool {
      if (i + 1 >= argc) return false;
      *dst = argv[++i];
      return true;
    };
    if (a == "--local") force_local = true;
    else if (a == "--resources-dir") {
      if (!next(&resources_dir)) return 2;
    } else if (a == "--user-data-dir") {
      if (!next(&user_dir)) return 2;
    } else if (a == "--shared-data-dir") {
      if (!next(&shared_dir)) return 2;
    } else if (a == "--runtime-dir") {
      if (!next(&runtime_dir)) return 2;
    } else if (a == "--instance") {
      if (!next(&instance)) return 2;
    } else if (a == "--help" || a == "-h") {
      std::printf(
          "usage: autoime-deploy [--local] [--instance TAG] "
          "[--resources-dir DIR] [--user-data-dir DIR] "
          "[--shared-data-dir DIR] [--runtime-dir DIR]\n");
      return 0;
    } else {
      std::fprintf(stderr, "unknown option: %s\n", a.c_str());
      return 2;
    }
  }

  const std::string exe_dir = ExeDir(argv[0]);
  if (resources_dir.empty()) {
    resources_dir = linux_deploy::ResolveResourcesDir(exe_dir);
  }
  if (user_dir.empty()) user_dir = linux_deploy::DefaultUserDir();
  if (shared_dir.empty()) shared_dir = linux_deploy::ResolveSharedDataDir();
  if (runtime_dir.empty()) runtime_dir = linux_deploy::DefaultRuntimeDir();

  if (!force_local) {
    linux_engine::UdsEngineClient client;
    client.SetRuntimeDir(runtime_dir);
    client.SetInstance(instance);
    std::string err;
    if (client.Connect(&err)) {
      bool ok = false, fallback = false, disabled = false;
      std::string schema, version, detail, dep_err;
      if (!client.Deploy(resources_dir, user_dir, &ok, &fallback, &disabled,
                         &schema, &version, &detail, &dep_err)) {
        std::fprintf(stderr, "owner deploy failed: %s\n", dep_err.c_str());
        return 1;
      }
      std::printf("via=owner ok=%d fallback=%d disabled=%d schema=%s version=%s\n",
                  ok ? 1 : 0, fallback ? 1 : 0, disabled ? 1 : 0,
                  schema.c_str(), version.c_str());
      return ok ? 0 : 1;
    }
  }

  linux_engine::LinuxRimeEngine engine;
  engine.SetExeDir(exe_dir);
  engine.SetPaths(resources_dir, user_dir, shared_dir, runtime_dir);
  std::string err;
  const bool ok = engine.Redeploy(&err);
  std::printf("via=local ok=%d fallback=%d disabled=%d schema=%s version=%s\n",
              ok ? 1 : 0, engine.fallback() ? 1 : 0, engine.disabled() ? 1 : 0,
              engine.schema().c_str(), engine.resources_version().c_str());
  if (!ok) {
    std::fprintf(stderr, "local deploy failed: %s\n", err.c_str());
    return 1;
  }
  return 0;
}
