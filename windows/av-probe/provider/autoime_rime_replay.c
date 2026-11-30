#include "autoime_rime_replay.h"

int replay_command(const uint8_t* request, uint64_t len);
int replay_read(const uint8_t* request, uint64_t len, uint8_t* dst, uint64_t cap);

int rime_op(const uint8_t* request, uint64_t len) {
  return replay_command(request, len);
}

int rime_read(const uint8_t* request, uint64_t len, uint8_t* dst, uint64_t cap) {
  return replay_read(request, len, dst, cap);
}
