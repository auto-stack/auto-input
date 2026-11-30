#include "autoime_rime_info.h"

int read_rime_version(const uint8_t* path, uint64_t path_len);

int rime_version(const uint8_t* path, uint64_t path_len) {
  return read_rime_version(path, path_len);
}
