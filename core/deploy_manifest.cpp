// AutoIME - cross-platform resource manifest and hash helpers (PLAN-021).
#include "deploy_manifest.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace autoime {
namespace deploy_core {

uint64_t Fnv1a64(const char* data, size_t size) {
  uint64_t hash = 1469598103934665603ULL;
  for (size_t i = 0; i < size; ++i) {
    hash ^= static_cast<unsigned char>(data[i]);
    hash *= 1099511628211ULL;
  }
  return hash;
}

std::string VersionString(uint64_t digest) {
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "r%016llx",
                static_cast<unsigned long long>(digest));
  return buffer;
}

std::string PhraseVersionOf(const std::string& bytes) {
  long long h = 1469598103LL;
  for (unsigned char b : bytes) {
    h = (h * 1000003LL + static_cast<long long>(b)) % 2147483647LL;
  }
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%lld", h);
  return buffer;
}

Manifest BuildManifest(const std::string& resources_dir, std::string* error) {
  Manifest manifest;
  std::string combined;
  const std::filesystem::path base = std::filesystem::u8path(resources_dir);
  for (const char* name : kManagedResources) {
    const std::filesystem::path path = base / std::filesystem::u8path(name);
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
      if (error) *error = std::string("missing resource: ") + name;
      return Manifest{};
    }
    const std::streamoff sz = in.tellg();
    if (sz < 0) {
      if (error) *error = std::string("unreadable resource: ") + name;
      return Manifest{};
    }
    std::string data(static_cast<size_t>(sz), '\0');
    if (sz > 0 && (!in.seekg(0) || !in.read(&data[0], sz))) {
      if (error) *error = std::string("unreadable resource: ") + name;
      return Manifest{};
    }
    FileEntry entry;
    entry.name = name;
    entry.size = data.size();
    entry.hash = Fnv1a64(data.data(), data.size());
    manifest.files.push_back(entry);
    combined += name;
    combined += std::to_string(entry.size);
    combined += std::to_string(entry.hash);
  }
  manifest.digest = Fnv1a64(combined.data(), combined.size());
  return manifest;
}

}  // namespace deploy_core
}  // namespace autoime
