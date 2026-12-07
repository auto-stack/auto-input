// AutoInput Linux - core unit tests (PLAN-021 V-01).
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#define REQUIRE(cond)                                                          \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "REQUIRE failed at %s:%d: %s\n", __FILE__,          \
                   __LINE__, #cond);                                           \
      std::abort();                                                            \
    }                                                                          \
  } while (0)

#include <rime_api.h>
#include <unistd.h>

#include "deploy_manifest.h"
#include "diag.h"
#include "linux_deployment.h"
#include "offline_lookup.h"
#include "user_settings.h"

namespace fs = std::filesystem;

namespace {

std::string MakeTempDir(const char* tag) {
  const std::string p =
      "/tmp/autoinput-core-test-" + std::string(tag) + "-" +
      std::to_string(::getpid()) + "-" + std::to_string(std::rand());
  fs::create_directories(p);
  return p;
}

std::string ReadFile(const std::string& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

void WriteFile(const std::string& p, const std::string& data) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

void TestUserSettings() {
  const std::string dir = MakeTempDir("settings");
  const std::string path = dir + "/settings.ini";

  autoime::UserSettings s;
  std::string err;
  REQUIRE(autoime::LoadUserSettings(path, &s, &err));
  REQUIRE(s.programmer_mode == true);
  REQUIRE(s.traditional == false);
  REQUIRE(s.full_width == false);
  REQUIRE(s.ascii_punct == false);
  REQUIRE(s.generation == 0);

  s.traditional = true;
  s.programmer_mode = false;
  REQUIRE(autoime::SaveUserSettings(path, &s, &err));
  REQUIRE(s.generation == 1);

  autoime::UserSettings loaded;
  REQUIRE(autoime::LoadUserSettings(path, &loaded, &err));
  REQUIRE(loaded.traditional == true);
  REQUIRE(loaded.programmer_mode == false);
  REQUIRE(loaded.generation == 1);

  // Unknown version must be rejected, leaving caller state intact.
  const std::string bad_path = dir + "/bad.ini";
  WriteFile(bad_path, "version=99\ntraditional=0\n");
  autoime::UserSettings kept = loaded;
  REQUIRE(!autoime::LoadUserSettings(bad_path, &kept, &err));
  REQUIRE(kept.traditional == true);
  REQUIRE(kept.generation == 1);

  fs::remove_all(dir);
  std::printf("[PASS] V-01 UserSettings\n");
}

void TestDeploymentAndRollback() {
  const std::string dir = MakeTempDir("deploy");
  const std::string res_dir = dir + "/resources";
  const std::string user_dir = dir + "/user";
  const std::string rt_dir = dir + "/rt";
  fs::create_directories(res_dir + "/lua");

  for (const char* name : autoime::deploy_core::kManagedResources) {
    const fs::path dst = fs::path(res_dir) / name;
    fs::create_directories(dst.parent_path());
    WriteFile(dst.string(), std::string("# ") + name + "\n");
  }
  for (const char* tmpl : autoime::deploy_core::kUserTemplates) {
    WriteFile(res_dir + "/" + tmpl, std::string("# template ") + tmpl + "\n");
  }

  auto st = autoime::linux_deploy::Prepare(res_dir, user_dir, rt_dir);
  REQUIRE(st.ok && st.copied && !st.unchanged);
  for (const char* name : autoime::deploy_core::kManagedResources) {
    REQUIRE(fs::exists(fs::path(user_dir) / name));
  }
  for (const char* tmpl : autoime::deploy_core::kUserTemplates) {
    REQUIRE(fs::exists(fs::path(user_dir) / tmpl));
  }
  autoime::linux_deploy::Commit(user_dir);

  // Second run is unchanged fast-path.
  auto st2 = autoime::linux_deploy::Prepare(res_dir, user_dir, rt_dir);
  REQUIRE(st2.ok && st2.unchanged && !st2.copied);

  // Edit user template and update managed file -> user template must be preserved.
  const std::string custom_phrase = user_dir + "/custom_phrase.txt";
  WriteFile(custom_phrase, "myphrase\t100\n");
  WriteFile(res_dir + "/autoime_pinyin.schema.yaml", "# updated schema\n");

  auto st3 = autoime::linux_deploy::Prepare(res_dir, user_dir, rt_dir);
  REQUIRE(st3.ok && st3.copied);
  REQUIRE(ReadFile(custom_phrase) == "myphrase\t100\n");

  // Rollback restores previous managed file.
  std::string rb_detail;
  REQUIRE(autoime::linux_deploy::Rollback(user_dir, &rb_detail));
  REQUIRE(ReadFile(user_dir + "/autoime_pinyin.schema.yaml") ==
         "# autoime_pinyin.schema.yaml\n");
  REQUIRE(ReadFile(custom_phrase) == "myphrase\t100\n");

  fs::remove_all(dir);
  std::printf("[PASS] V-01 LinuxDeployment & Rollback\n");
}

void TestOfflineLookup() {
  const std::string shared_dir = autoime::linux_deploy::ResolveSharedDataDir();
  REQUIRE(!shared_dir.empty());
  RimeApi* api = rime_get_api();
  REQUIRE(api != nullptr);

  autoime::OfflineLookupCache cache;
  std::vector<std::string> items;
  bool more = false;
  REQUIRE(cache.LookupUtf8(shared_dir, api, autoime::LookupKind::kSymbol, "", 0,
                          &items, &more));
  REQUIRE(items.empty() && !more);

  REQUIRE(cache.LookupUtf8(shared_dir, api, autoime::LookupKind::kSymbol,
                          "dunhao", 0, &items, &more));
  REQUIRE(items.size() == 1 && items[0] == "\xE3\x80\x81" && !more);

  REQUIRE(cache.LookupUtf8(shared_dir, api, autoime::LookupKind::kSymbol,
                          "jifen", 0, &items, &more));
  REQUIRE(items.size() == 1 && items[0] == "\xE2\x88\xAB" && !more);

  REQUIRE(cache.LookupUtf8(shared_dir, api, autoime::LookupKind::kSymbol, "sx",
                          0, &items, &more));
  REQUIRE(items.size() == 5 && more);

  // Invalid symbol code is rejected.
  REQUIRE(!cache.LookupUtf8(shared_dir, api, autoime::LookupKind::kSymbol,
                           "bad/code", 0, &items, &more));

  std::printf("[PASS] V-01 OfflineLookupCache (201 categories + dunhao/jifen)\n");
}

}  // namespace

int main() {
  TestUserSettings();
  TestDeploymentAndRollback();
  TestOfflineLookup();
  return 0;
}
