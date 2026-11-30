// auto-ffi-c provider autoime_rime_replay/1 target=x86_64-pc-windows-msvc
typedef unsigned char uint8_t;
typedef unsigned long long uint64_t;

// auto-ffi-c fn rime_op form=pure ret=i32
int rime_op(const uint8_t* request, uint64_t len);

// auto-ffi-c fn rime_read form=pure ret=i32
int rime_read(const uint8_t* request, uint64_t len, uint8_t* dst, uint64_t cap);
