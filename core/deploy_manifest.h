// AutoIME - cross-platform resource manifest and hash helpers (PLAN-021).
#ifndef AUTOIME_CORE_DEPLOY_MANIFEST_H_
#define AUTOIME_CORE_DEPLOY_MANIFEST_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace autoime {
namespace deploy_core {

struct FileEntry {
  std::string name;
  uint64_t size = 0;
  uint64_t hash = 0;  // FNV-1a 64 over the file bytes
};

struct Manifest {
  std::vector<FileEntry> files;
  uint64_t digest = 0;  // combined content hash = resource version identity
  bool empty() const { return files.empty(); }
};

inline constexpr const char* kManagedResources[] = {
    "lua/autoime_segment.lua",
    "autoime_pinyin.schema.yaml",
    "autoime_terms.schema.yaml",
    "autoime_en.schema.yaml",
    "autoime_words.schema.yaml",
    "autoime_user_terms.schema.yaml",
    "autoime_personal.schema.yaml",
    "autoime_terms.dict.yaml",
    "autoime_en.dict.yaml",
    "autoime_words.dict.yaml",
};

inline constexpr const char* kUserTemplates[] = {
    "custom_phrase.txt",
    "autoime_user_terms.dict.yaml",
    "autoime_personal.dict.yaml",
};

uint64_t Fnv1a64(const char* data, size_t size);
std::string VersionString(uint64_t digest);
std::string PhraseVersionOf(const std::string& bytes);
Manifest BuildManifest(const std::string& resources_dir, std::string* error);

}  // namespace deploy_core
}  // namespace autoime

#endif  // AUTOIME_CORE_DEPLOY_MANIFEST_H_
