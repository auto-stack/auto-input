// auto-ffi-c provider autoime_rime_info/1 target=x86_64-pc-windows-msvc
typedef unsigned char uint8_t;
typedef unsigned long long uint64_t;

// auto-ffi-c fn rime_version form=pure ret=i32
int rime_version(const uint8_t* path, uint64_t path_len);
