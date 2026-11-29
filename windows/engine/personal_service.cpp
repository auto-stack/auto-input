// AutoInput personal lexicon transaction - implementation (PLAN-003 T-02).
#include "personal_service.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

namespace autoime {
namespace {

std::wstring Wide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

std::vector<std::string> Utf8Chars(const std::string& text) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < text.size()) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > text.size()) len = 1;
    out.push_back(text.substr(i, len));
    i += len;
  }
  return out;
}

// Restores the previous table bytes (or removes a file that did not exist).
// P003-F1: the path goes through the UTF-8 -> UTF-16 boundary (a Chinese user
// name must not be widened byte by byte) and every step is checked; false is
// returned with the reason so the caller can tell the user the profile could
// not be put back. P003-F8: the temporary file never survives a failure.
bool RestoreFile(const std::string& path, const std::string& bytes,
                 bool existed, std::string* error) {
  auto fail = [error](const char* what, DWORD code) {
    if (error)
      *error = std::string("恢复个人词库失败：") + what + "（错误 " +
                std::to_string(code) + "）";
    return false;
  };
  if (!existed) {
    if (!DeleteFileW(Wide(path).c_str())) {
      const DWORD code = GetLastError();
      if (code != ERROR_FILE_NOT_FOUND) return fail("删除新建的词表", code);
    }
    return true;
  }
  const std::string tmp = path + ".restore";
  HANDLE h = CreateFileW(Wide(tmp).c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return fail("无法创建临时文件", GetLastError());
  DWORD written = 0;
  if (!WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written,
                 nullptr) ||
      written != bytes.size()) {
    const DWORD code = GetLastError();
    CloseHandle(h);
    DeleteFileW(Wide(tmp).c_str());
    return fail("写入临时文件", code);
  }
  const BOOL flushed = FlushFileBuffers(h);
  const DWORD flush_error = GetLastError();
  CloseHandle(h);
  if (!flushed) {
    DeleteFileW(Wide(tmp).c_str());
    return fail("写入临时文件", flush_error);
  }
  if (!MoveFileExW(Wide(tmp).c_str(), Wide(path).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD code = GetLastError();
    DeleteFileW(Wide(tmp).c_str());
    return fail("替换词表", code);
  }
  return true;
}

// P003-F6 test seam: with AUTOIME_PERSONAL_TEST_FAIL_VERIFY=1 the post-deploy
// verification reports "not recalled" for every save, which drives the
// rollback branch (write, redeploy, restore, redeploy) in a test. It can only
// make a save fail and roll back, so it is harmless outside tests.
bool ForcedVerifyFailure() {
  // GetEnvironmentVariableW, not getenv: the UCRT answers narrow getenv from
  // a cache that SetEnvironmentVariable does not refresh.
  wchar_t value[4] = {};
  const DWORD n = GetEnvironmentVariableW(L"AUTOIME_PERSONAL_TEST_FAIL_VERIFY",
                                          value, 4);
  return n == 1 && value[0] == L'1';
}

}  // namespace

RecallProbe::RecallProbe(RimeEngine& engine) : engine_(engine) {
  session_ = engine_.CreateSession();
  if (!session_) return;
  // Fixed output preferences: recall must not depend on the user's 简繁/字宽/
  // 标点 choice, only on whether the stored text comes back.
  engine_.SetOption(session_, "simplification", true);
  engine_.SetOption(session_, "full_shape", false);
  engine_.SetOption(session_, "ascii_punct", false);
}

RecallProbe::~RecallProbe() {
  if (session_) {
    engine_.DestroySession(session_);
    session_ = 0;
  }
}

int RecallProbe::Rank(const std::string& keys, const std::wstring& target) {
  if (!session_) return 0;
  engine_.ClearComposition(session_);
  for (char c : keys) {
    const bool upper = c >= 'A' && c <= 'Z';
    engine_.ProcessKey(session_, static_cast<int>(c), upper ? 1 : 0);
  }
  int observed = 0;
  RimeEngine::Snapshot snapshot;
  if (!engine_.GetContext(session_, &snapshot)) return 0;
  for (int page = 0; page < 20; ++page) {
    for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
      ++observed;
      if (snapshot.candidates[i] == target) {
        engine_.ClearComposition(session_);
        return observed;
      }
    }
    if (snapshot.is_last_page) break;
    engine_.ProcessKey(session_, 0xff56, 0);  // Page_Down
    if (!engine_.GetContext(session_, &snapshot)) break;
  }
  engine_.ClearComposition(session_);
  return 0;
}

int RecallProbe::CharRank(const std::string& code, const std::string& ch) {
  std::string keys;
  for (char c : code) {
    if (c != ' ') keys.push_back(c);
  }
  return Rank(keys, Wide(ch));
}

bool PersonalAdd(RimeEngine& engine, const std::string& raw_text,
                 const std::string& reading, bool* already_present,
                 std::string* detail) {
  if (already_present) *already_present = false;
  // P003-F11: the stored and the verified word are the trimmed text.
  const std::string text = PinyinReadingSource::TrimText(raw_text);
  PersonalLexicon lexicon;
  std::string error;
  if (!lexicon.Load(engine.user_data_dir(), &error)) {
    if (detail) *detail = error;
    return false;
  }
  const std::string before = lexicon.original_bytes();
  const bool existed = lexicon.existed();
  // P003-F10: verification must replay the reading that is actually stored.
  // Add() normalises, so an unnormalised CLI reading ("AO SI") used to be
  // saved lowercase but replayed with Shift held, failing the recall check.
  std::string normalized;
  if (!PinyinReadingSource::NormalizeReading(reading, &normalized, &error)) {
    if (detail) *detail = error;
    return false;
  }
  if (!lexicon.Add(text, normalized, already_present, &error)) {
    if (detail) *detail = error.empty() ? "词条无效" : error;
    return false;
  }
  if (already_present && *already_present) {
    if (detail) *detail = "已存在相同文本与读音";
    return true;
  }
  if (!lexicon.Commit(&error)) {
    if (detail) *detail = error;
    return false;
  }
  std::string deploy_error;
  const bool deployed = engine.Redeploy(&deploy_error);
  int rank = 0;
  if (deployed) {
    RecallProbe probe(engine);
    rank = probe.Rank(PinyinReadingSource::Keys(normalized), Wide(text));
  }
  if (ForcedVerifyFailure()) rank = 0;
  if (!deployed || rank == 0) {
    std::string restore_error;
    const bool restored =
        RestoreFile(lexicon.path(), before, existed, &restore_error);
    std::string redeploy_error;
    const bool back = engine.Redeploy(&redeploy_error);
    if (detail) {
      *detail = !deployed ? ("部署失败：" + deploy_error)
                          : "写入后未召回该词，已回滚到上一版本";
      // The user must learn when the previous table is NOT back.
      if (!restored) *detail += "；" + restore_error;
      if (!back) *detail += "；回滚后重新部署失败：" + redeploy_error;
    }
    return false;
  }
  const std::string verified_keys = PinyinReadingSource::Keys(normalized);
  if (detail)
    *detail = "已核验召回（全拼 " + verified_keys + " 第 " +
              std::to_string(rank) + " 位）";
  return true;
}

bool PersonalDelete(RimeEngine& engine, const std::string& text,
                    const std::string& reading, int* removed,
                    std::string* detail) {
  if (removed) *removed = 0;
  PersonalLexicon lexicon;
  std::string error;
  if (!lexicon.Load(engine.user_data_dir(), &error)) {
    if (detail) *detail = error;
    return false;
  }
  const std::string before = lexicon.original_bytes();
  const bool existed = lexicon.existed();
  const size_t count_before = lexicon.entries().size();
  bool did_remove = false;
  if (!lexicon.Remove(text, reading, &did_remove, &error)) {
    if (detail) *detail = error;
    return false;
  }
  if (!did_remove) {
    if (detail) *detail = "个人词库没有该记录";
    return true;
  }
  // Remove() deletes one record per call: without an explicit reading, every
  // record of the text goes away.
  while (lexicon.Remove(text, reading, &did_remove, &error) && did_remove) {
  }
  if (!lexicon.Commit(&error)) {
    if (detail) *detail = error;
    return false;
  }
  std::string deploy_error;
  if (!engine.Redeploy(&deploy_error)) {
    std::string restore_error;
    const bool restored =
        RestoreFile(lexicon.path(), before, existed, &restore_error);
    std::string redeploy_error;
    const bool back = engine.Redeploy(&redeploy_error);
    if (detail) {
      *detail = "部署失败，已恢复上一版本：" + deploy_error;
      if (!restored) *detail += "；" + restore_error;
      if (!back) *detail += "；回滚后重新部署失败：" + redeploy_error;
    }
    return false;
  }
  const size_t count_after = lexicon.entries().size();
  if (removed)
    *removed = static_cast<int>(count_before > count_after
                                    ? count_before - count_after
                                    : 0);
  if (detail) *detail = "已删除并重新部署";
  return true;
}

ReadingResult ResolveReading(RimeEngine& engine, const PinyinReadingSource& source,
                             const std::string& raw_text) {
  ReadingResult result;
  // P003-F11: trim what a paste left around the word before judging it.
  const std::string text = PinyinReadingSource::TrimText(raw_text);
  std::vector<std::string> word_codes;
  std::vector<std::vector<std::string>> per_char;
  std::string error;
  if (!source.Candidates(text, &word_codes, &per_char, &error)) {
    result.error = error.empty() ? "无法判定读音" : error;
    return result;
  }
  RecallProbe probe(engine);
  if (!probe.ok()) {
    result.error = "共享引擎不可用，无法判定读音";
    return result;
  }
  const std::wstring target = Wide(text);
  std::vector<std::string> candidates;
  auto push = [&candidates](const std::string& reading) {
    std::string normalized;
    std::string normalize_error;
    if (!PinyinReadingSource::NormalizeReading(reading, &normalized,
                                               &normalize_error))
      return;
    if (normalized.size() > PinyinReadingSource::MaxReadingLength()) return;
    for (const std::string& seen : candidates) {
      if (seen == normalized) return;
    }
    candidates.push_back(normalized);
  };
  for (const std::string& code : word_codes) push(code);

  // Primary reading per character: the code that actually yields the character,
  // best position first.
  const std::vector<std::string> chars = Utf8Chars(text);
  std::vector<size_t> chosen(per_char.size(), 0);
  for (size_t i = 0; i < per_char.size(); ++i) {
    int best_rank = 0;
    for (size_t c = 0; c < per_char[i].size(); ++c) {
      const int rank = probe.CharRank(
          per_char[i][c], i < chars.size() ? chars[i] : std::string());
      if (rank > 0 && (best_rank == 0 || rank < best_rank)) {
        best_rank = rank;
        chosen[i] = c;
      }
    }
  }
  auto assemble = [&per_char, &chosen](size_t override_index,
                                       size_t override_code) {
    std::string reading;
    for (size_t i = 0; i < per_char.size(); ++i) {
      if (!reading.empty()) reading += " ";
      const size_t pick = (i == override_index) ? override_code : chosen[i];
      reading += per_char[i][pick];
    }
    return reading;
  };
  push(assemble(per_char.size(), 0));
  for (size_t i = 0; i < per_char.size(); ++i) {
    for (size_t c = 0; c < per_char[i].size(); ++c) {
      if (c == chosen[i]) continue;
      push(assemble(i, c));
      if (candidates.size() >= 8) break;
    }
    if (candidates.size() >= 8) break;
  }

  // Keep the readings that really recall the whole text, best position first.
  std::vector<std::pair<int, std::string>> verified;
  for (const std::string& reading : candidates) {
    const int rank = probe.Rank(PinyinReadingSource::Keys(reading), target);
    if (rank > 0) verified.emplace_back(rank, reading);
  }
  std::stable_sort(verified.begin(), verified.end(),
                   [](const std::pair<int, std::string>& a,
                      const std::pair<int, std::string>& b) {
                     return a.first < b.first;
                   });
  if (!verified.empty()) {
    for (const auto& entry : verified) {
      result.options.push_back(ReadingOption{
          entry.second,
          "验证召回：第 " + std::to_string(entry.first) + " 位候选"});
      if (result.options.size() >= 4) break;
    }
    result.ok = true;
    return result;
  }
  if (candidates.empty()) {
    result.error = "无法判定读音";
    return result;
  }
  result.options.push_back(ReadingOption{
      candidates.front(),
      per_char.size() > 1 ? "按字读音（共享词库未收录该词，保存后核验）"
                          : "单字读音（保存后核验）"});
  result.ok = true;
  return result;
}

}  // namespace autoime
