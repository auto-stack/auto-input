#include <windows.h>

#include "rime_api.h"

typedef RimeApi* (*GetRimeApi)(void);

// Each component fits in two decimal places. For example, 1.13.1 => 11301.
static int encode_version(const char* version) {
  if (!version) return -4;
  int result = 0;
  for (int part = 0; part < 3; ++part) {
    int value = 0;
    unsigned digits = 0;
    while (*version >= '0' && *version <= '9' && digits < 2) {
      value = 10 * value + *version++ - '0';
      ++digits;
    }
    if (digits == 0 || *version != (part < 2 ? '.' : '\0')) return -4;
    if (part < 2) ++version;
    result = 100 * result + value;
  }
  return result;
}

int read_rime_version(const uint8_t* path, uint64_t path_len) {
  wchar_t absolute_path[MAX_PATH];
  if (path_len < 4 || path_len >= MAX_PATH || path[1] != ':' ||
      (path[2] != '/' && path[2] != '\\')) return -1;
  int converted = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
      (const char*)path, (int)path_len, absolute_path, MAX_PATH - 1);
  if (converted == 0) return -1;
  for (int i = 0; i < converted; ++i) {
    if (!absolute_path[i]) return -1;
  }
  absolute_path[converted] = L'\0';

  HMODULE module = LoadLibraryExW(absolute_path, NULL,
      LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!module) return -2;
  GetRimeApi get_api = (GetRimeApi)GetProcAddress(module, "rime_get_api");
  RimeApi* api = get_api ? get_api() : NULL;
  int result = api && RIME_API_AVAILABLE(api, get_version)
      ? encode_version(api->get_version()) : -3;
  FreeLibrary(module);
  return result;
}
