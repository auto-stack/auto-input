#include <windows.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rime_api.h"

enum { INVALID = -1, LOAD_FAILED = -2, API_FAILED = -3, STALE = -4,
       TOO_SMALL = -5, RIME_FAILED = -6, UNSAFE_PROFILE = -7, OVERFLOW = -8 };
enum { TEXT_CAP = 8192, SESSION_COUNT = 8 };

typedef RimeApi* (*GetRimeApi)(void);

typedef struct {
  int handle;
  RimeSessionId native;
  char commit[TEXT_CAP];
  size_t commit_size;
} Session;

// One Windows AV replay process, one thread, one Rime instance.
static HMODULE module;
static RimeApi* api;
static Session sessions[SESSION_COUNT];
static int next_handle;
static char published[TEXT_CAP];
static size_t published_size;

static int read_wide_path(const char* path, wchar_t* wide) {
  return strlen(path) >= 3 && path[1] == ':' &&
      (path[2] == '/' || path[2] == '\\') &&
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, MAX_PATH);
}

static int actual_directory(const char* path, wchar_t* resolved) {
  wchar_t wide[MAX_PATH];
  if (!read_wide_path(path, wide)) return 0;
  DWORD attrs = GetFileAttributesW(wide);
  if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return 0;
  HANDLE file = CreateFileW(wide, FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
      FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (file == INVALID_HANDLE_VALUE) return 0;
  BY_HANDLE_FILE_INFORMATION info;
  DWORD size = GetFinalPathNameByHandleW(file, resolved, MAX_PATH, FILE_NAME_NORMALIZED);
  int directory = GetFileInformationByHandle(file, &info) &&
      (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
  CloseHandle(file);
  return directory && size && size < MAX_PATH;
}

static int direct_child(const wchar_t* root, const wchar_t* path) {
  const size_t len = wcslen(root);
  return _wcsnicmp(root, path, len) == 0 && path[len] == L'\\' &&
      path[len + 1] && !wcschr(path + len + 1, L'\\');
}

static int protected_profile(const wchar_t* profile) {
  wchar_t local[MAX_PATH];
  DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
  if (!len || len >= MAX_PATH) return 1;
  if (wcscat_s(local, MAX_PATH, L"\\AutoIME")) return 1;
  wchar_t canonical[MAX_PATH];
  DWORD chars = GetFullPathNameW(local, MAX_PATH, canonical, NULL);
  if (!chars || chars >= MAX_PATH - 4) return 1;
  // Probe profiles must stay outside the production AutoIME tree. The file
  // handle path begins with the Win32 long-path prefix.
  return wcsncmp(profile, L"\\\\?\\", 4) == 0 &&
      wcslen(profile) >= 4 + chars &&
      _wcsnicmp(profile + 4, canonical, chars) == 0 &&
      (profile[4 + chars] == L'\\' || !profile[4 + chars]);
}

static char* next_field(char* text) {
  char* end = strchr(text, '\n');
  if (!end) return NULL;
  *end = '\0';
  return end + 1;
}

static int open_rime(char* dll_path) {
  if (module) return INVALID;
  char* data = next_field(dll_path);
  char* root = data ? next_field(data) : NULL;
  char* profile = root ? next_field(root) : NULL;
  if (!profile || strchr(profile, '\n')) return INVALID;
  wchar_t root_final[MAX_PATH], profile_final[MAX_PATH], dll[MAX_PATH];
  if (!actual_directory(root, root_final) || !actual_directory(profile, profile_final) ||
      !direct_child(root_final, profile_final) || protected_profile(profile_final))
    return UNSAFE_PROFILE;
  if (!read_wide_path(dll_path, dll)) return INVALID;
  HMODULE loaded = LoadLibraryExW(dll, NULL,
      LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!loaded) return LOAD_FAILED;
  GetRimeApi accessor = (GetRimeApi)GetProcAddress(loaded, "rime_get_api");
  RimeApi* engine = accessor ? accessor() : NULL;
#define HAS(name) RIME_API_AVAILABLE(engine, name)
  if (!(engine && HAS(setup) && HAS(initialize) && HAS(finalize) && HAS(get_version) &&
      HAS(create_session) && HAS(destroy_session) && HAS(select_schema) && HAS(process_key) &&
      HAS(clear_composition) && HAS(get_context) && HAS(free_context) && HAS(get_commit) &&
      HAS(free_commit) && HAS(get_status) && HAS(free_status) && HAS(select_candidate) &&
      HAS(candidate_list_begin) && HAS(candidate_list_next) && HAS(candidate_list_end))) {
    FreeLibrary(loaded);
    return API_FAILED;
  }
#undef HAS
  module = loaded;
  api = engine;
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = data;
  traits.user_data_dir = profile;
  traits.distribution_name = "AutoInput probe";
  traits.distribution_code_name = "autoime-av-replay";
  traits.distribution_version = "0.1.0";
  traits.app_name = "rime.autoime-av-replay";
  traits.min_log_level = 2;
  traits.log_dir = "";
  api->setup(&traits);
  api->initialize(&traits);
  return 0;
}

static void discard_session(Session* session) {
  api->destroy_session(session->native);
  memset(session, 0, sizeof(*session));
}

static void close_rime(void) {
  for (int i = 0; i < SESSION_COUNT; ++i)
    if (sessions[i].handle) discard_session(&sessions[i]);
  api->finalize();
  FreeLibrary(module);
  module = NULL;
  api = NULL;
  published_size = 0;
}

static int create_session(void) {
  if (next_handle == INT_MAX) return OVERFLOW;
  for (int i = 0; i < SESSION_COUNT; ++i) {
    if (sessions[i].handle) continue;
    RimeSessionId native = api->create_session();
    if (!native) return RIME_FAILED;
    if (!api->select_schema(native, "autoime_pinyin")) {
      api->destroy_session(native);
      return RIME_FAILED;
    }
    sessions[i].native = native;
    sessions[i].handle = ++next_handle;
    return sessions[i].handle;
  }
  return OVERFLOW;
}

static int decode_request(const uint8_t* bytes, uint64_t len, char* request) {
  if (!len || len >= TEXT_CAP || memchr(bytes, 0, (size_t)len)) return 0;
  memcpy(request, bytes, (size_t)len);
  request[len] = '\0';
  return 1;
}

static int number(char** text, int* result) {
  char* start = *text;
  if (*start == ' ') ++start;
  if (*start < '0' || *start > '9') return 0;
  char* end = NULL;
  unsigned long value = strtoul(start, &end, 10);
  if (value > INT_MAX) return 0;
  *text = end;
  *result = (int)value;
  return 1;
}

static Session* find_session(int handle) {
  for (int i = 0; i < SESSION_COUNT; ++i)
    if (handle && sessions[i].handle == handle) return &sessions[i];
  return NULL;
}

static int rank_candidate(Session* session, const char* text) {
  RimeCandidateListIterator iterator = {0};
  if (!api->candidate_list_begin(session->native, &iterator)) return 0;
  int rank = 0;
  while (api->candidate_list_next(&iterator)) {
    if (iterator.candidate.text && strcmp(iterator.candidate.text, text) == 0) {
      rank = iterator.index + 1;
      break;
    }
  }
  api->candidate_list_end(&iterator);
  return rank;
}

static int context_number(Session* session, const char* command) {
  RIME_STRUCT(RimeContext, context);
  if (!api->get_context(session->native, &context)) return RIME_FAILED;
  int value = INVALID;
  if (strcmp(command, "cursor") == 0) value = context.composition.cursor_pos;
  if (strcmp(command, "start") == 0) value = context.composition.sel_start;
  if (strcmp(command, "end") == 0) value = context.composition.sel_end;
  if (strcmp(command, "page") == 0) value = context.menu.page_no;
  if (strcmp(command, "count") == 0) value = context.menu.num_candidates;
  if (strcmp(command, "highlight") == 0) value = context.menu.highlighted_candidate_index;
  api->free_context(&context);
  return value;
}

static int pending_commit(Session* session) {
  if (session->commit_size) return (int)session->commit_size;
  RIME_STRUCT(RimeCommit, commit);
  if (!api->get_commit(session->native, &commit)) return 0;
  const size_t size = commit.text ? strlen(commit.text) : 0;
  if (size < sizeof(session->commit)) {
    if (size) memcpy(session->commit, commit.text, size);
    session->commit[size] = '\0';
    session->commit_size = size;
  }
  api->free_commit(&commit);
  return size < sizeof(session->commit) ? (int)size : OVERFLOW;
}

int replay_command(const uint8_t* bytes, uint64_t len) {
  char command[TEXT_CAP];
  if (!decode_request(bytes, len, command)) return INVALID;
  if (strncmp(command, "open\n", 5) == 0) return open_rime(command + 5);
  if (strcmp(command, "closed") == 0) return api == NULL;
  if (!api) return STALE;
  if (strcmp(command, "close") == 0) {
    close_rime();
    return 0;
  }
  if (strcmp(command, "new") == 0) return create_session();

  char* args = strchr(command, ' ');
  if (!args) return INVALID;
  *args++ = '\0';
  int handle;
  if (!number(&args, &handle)) return INVALID;
  if (strcmp(command, "byte") == 0)
    return !*args && (size_t)handle < published_size ? (uint8_t)published[handle] : INVALID;
  Session* session = find_session(handle);
  if (!session) return STALE;
  if (strcmp(command, "rank") == 0 && *args == ' ' && args[1])
    return rank_candidate(session, args + 1);
  if (strcmp(command, "key") == 0) {
    int key, mask;
    if (!number(&args, &key) || !number(&args, &mask) || *args) return INVALID;
    return api->process_key(session->native, key, mask) ? 1 : 0;
  }
  if (strcmp(command, "pick") == 0) {
    int index;
    if (!number(&args, &index) || *args) return INVALID;
    return api->select_candidate(session->native, (size_t)index) ? 1 : 0;
  }
  if (*args) return INVALID;
  if (strcmp(command, "drop") == 0) {
    discard_session(session);
    return 0;
  }
  if (strcmp(command, "clear") == 0) {
    api->clear_composition(session->native);
    return 0;
  }
  if (strcmp(command, "commit_size") == 0) return pending_commit(session);
  return context_number(session, command);
}

static int copy_result(const char* text, uint8_t* dst, uint64_t cap) {
  const size_t size = text ? strlen(text) : 0;
  if (size >= TEXT_CAP) return OVERFLOW;
  if (size > cap) return TOO_SMALL;
  if (size) {
    memcpy(dst, text, size);
    memcpy(published, text, size);
  }
  published_size = size;
  return (int)size;
}

static int take_commit(Session* session, uint8_t* dst, uint64_t cap) {
  int pending = pending_commit(session);
  if (pending <= 0) return pending;
  int result = copy_result(session->commit, dst, cap);
  if (result >= 0) session->commit_size = 0;
  return result;
}

int replay_read(const uint8_t* bytes, uint64_t len, uint8_t* dst, uint64_t cap) {
  char command[TEXT_CAP];
  published_size = 0;
  if (!decode_request(bytes, len, command)) return INVALID;
  if (!api) return STALE;
  if (strcmp(command, "version") == 0) return copy_result(api->get_version(), dst, cap);
  if (strcmp(command, "module") == 0) {
    wchar_t path[MAX_PATH];
    char utf8[4 * MAX_PATH];
    DWORD size = GetModuleFileNameW(module, path, MAX_PATH);
    if (!size || size == MAX_PATH || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        path, -1, utf8, sizeof(utf8), NULL, NULL)) return RIME_FAILED;
    return copy_result(utf8, dst, cap);
  }
  char* args = strchr(command, ' ');
  if (!args) return INVALID;
  *args++ = '\0';
  int handle, index = -1;
  if (!number(&args, &handle)) return INVALID;
  Session* session = find_session(handle);
  if (!session) return STALE;
  if ((strcmp(command, "candidate") == 0 || strcmp(command, "label") == 0) &&
      !number(&args, &index)) return INVALID;
  if (*args) return INVALID;
  if (strcmp(command, "commit") == 0) return take_commit(session, dst, cap);
  if (strcmp(command, "schema") == 0) {
    RIME_STRUCT(RimeStatus, status);
    if (!api->get_status(session->native, &status)) return RIME_FAILED;
    const int result = copy_result(status.schema_id, dst, cap);
    api->free_status(&status);
    return result;
  }
  RIME_STRUCT(RimeContext, context);
  if (!api->get_context(session->native, &context)) return RIME_FAILED;
  int result = INVALID;
  if (strcmp(command, "preedit") == 0)
    result = copy_result(context.composition.preedit, dst, cap);
  if (strcmp(command, "layout") == 0) {
    char offsets[96];
    const int len = snprintf(offsets, sizeof(offsets), "%d,%d,%d",
        context.composition.cursor_pos, context.composition.sel_start,
        context.composition.sel_end);
    if (len >= 0 && (size_t)len < sizeof(offsets)) result = copy_result(offsets, dst, cap);
  }
  if (index >= 0 && index < context.menu.num_candidates) {
    if (strcmp(command, "candidate") == 0 && context.menu.candidates)
      result = copy_result(context.menu.candidates[index].text, dst, cap);
    if (strcmp(command, "label") == 0) {
      const char* label = context.select_labels ? context.select_labels[index] : NULL;
      if (label && *label) result = copy_result(label, dst, cap);
      else if (context.menu.select_keys && (size_t)index < strlen(context.menu.select_keys)) {
        const char key[] = {context.menu.select_keys[index], '\0'};
        result = copy_result(key, dst, cap);
      }
    }
  }
  api->free_context(&context);
  return result;
}
