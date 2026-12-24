#include "programming_vocabulary_store.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <utility>

namespace autoime {
namespace {

constexpr size_t kMaxVocabularyFileBytes = 262144;
constexpr size_t kDedupeWindow = 4096;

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

bool ReadWhole(const std::string& path, std::string* out, bool* missing) {
  *missing = false;
  out->clear();
  HANDLE file = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
      *missing = true;
      return true;
    }
    return false;
  }
  char buffer[4096];
  bool ok = true;
  for (;;) {
    DWORD read = 0;
    if (!ReadFile(file, buffer, sizeof(buffer), &read, nullptr)) {
      ok = false;
      break;
    }
    if (read == 0) break;
    out->append(buffer, read);
    if (out->size() > kMaxVocabularyFileBytes) {
      ok = false;
      break;
    }
  }
  CloseHandle(file);
  return ok;
}

bool WriteAtomic(const std::string& path, const std::string& data,
                 std::string* detail) {
  if (data.size() > kMaxVocabularyFileBytes) {
    if (detail) *detail = "编程词汇数据超过容量上限";
    return false;
  }
  const std::string temp = path + ".tmp";
  HANDLE file = CreateFileW(Wide(temp).c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    if (detail) *detail = "无法写入编程词汇档案";
    return false;
  }
  bool wrote = true;
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD count = 0;
    const DWORD chunk = static_cast<DWORD>(
        (std::min)(data.size() - offset, static_cast<size_t>(65536)));
    if (!WriteFile(file, data.data() + offset, chunk, &count, nullptr) ||
        count == 0) {
      wrote = false;
      break;
    }
    offset += count;
  }
  if (wrote) wrote = FlushFileBuffers(file) != 0;
  CloseHandle(file);
  if (!wrote) {
    DeleteFileW(Wide(temp).c_str());
    if (detail) *detail = "无法写入编程词汇档案";
    return false;
  }
  if (!MoveFileExW(Wide(temp).c_str(), Wide(path).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(Wide(temp).c_str());
    if (detail) *detail = "无法替换编程词汇档案，已保留上一份数据";
    return false;
  }
  return true;
}

uint32_t Increment(uint32_t value) {
  return value == (std::numeric_limits<uint32_t>::max)() ? value : value + 1;
}

}  // namespace

std::string ProgrammingVocabularyStore::PathForUserDir(
    const std::string& user_dir) {
  if (user_dir.empty()) return std::string();
  if (user_dir.back() == '\\' || user_dir.back() == '/')
    return user_dir + kProgrammingVocabularyFile;
  return user_dir + "\\" + kProgrammingVocabularyFile;
}

bool ProgrammingVocabularyStore::Load(const std::string& user_dir,
                                      std::string* detail,
                                      uint64_t process_nonce) {
  path_ = PathForUserDir(user_dir);
  words_.clear();
  pending_.clear();
  observation_events_.clear();
  confirmation_events_.clear();
  loaded_ = false;
  revision_ = process_nonce ? (process_nonce << 16) + 1 : 1;
  enabled_ = false;
  if (path_.empty()) {
    if (detail) *detail = "no user data directory";
    return false;
  }
  std::string body;
  bool missing = false;
  if (!ReadWhole(path_, &body, &missing)) {
    if (detail) *detail = "无法读取编程词汇档案";
    return false;
  }
  if (missing) {
    loaded_ = true;
    return true;
  }
  std::string error;
  if (!ParseProgrammingVocabulary(body, &words_, &error)) {
    if (detail) *detail = error.empty() ? "编程词汇档案损坏" : error;
    return false;
  }
  loaded_ = true;
  return true;
}

void ProgrammingVocabularyStore::SetEnabled(bool enabled) {
  if (enabled_ == enabled) return;
  enabled_ = enabled;
  if (!enabled_) pending_.clear();
  ++revision_;
}

uint64_t ProgrammingVocabularyStore::pending_expiry_ms(
    const std::string& word) const {
  const auto it = pending_.find(word);
  if (it == pending_.end()) return 0;
  return it->second.last_seen_ms + kProgrammingVocabularyPendingTtlMs;
}

bool ProgrammingVocabularyStore::Persist(
    const std::vector<ProgrammingVocabularyWord>& words,
    std::string* detail) const {
  return WriteAtomic(path_, SerializeProgrammingVocabulary(words), detail);
}

void ProgrammingVocabularyStore::RememberObservationEvent(uint64_t event_id) {
  observation_events_.push_back(event_id);
  if (observation_events_.size() > kDedupeWindow)
    observation_events_.pop_front();
}

bool ProgrammingVocabularyStore::SeenObservationEvent(uint64_t event_id) const {
  return std::find(observation_events_.begin(), observation_events_.end(),
                   event_id) != observation_events_.end();
}

void ProgrammingVocabularyStore::RememberConfirmationEvent(
    uint64_t confirmation_id) {
  confirmation_events_.push_back(confirmation_id);
  if (confirmation_events_.size() > kDedupeWindow)
    confirmation_events_.pop_front();
}

bool ProgrammingVocabularyStore::SeenConfirmationEvent(
    uint64_t confirmation_id) const {
  return std::find(confirmation_events_.begin(), confirmation_events_.end(),
                   confirmation_id) != confirmation_events_.end();
}

VocabularyObservation ProgrammingVocabularyStore::Observe(
    const std::string& word, uint64_t event_id, uint64_t now_ms) {
  VocabularyObservation result;
  result.revision = revision_;
  if (!loaded_) {
    result.detail = "编程词汇档案未成功读取";
    return result;
  }
  if (!enabled_) {
    result.detail = "学习编程词汇已关闭";
    return result;
  }
  if (!IsProgrammingVocabularyWord(word) ||
      IsSuspectedSensitiveProgrammingWord(word)) {
    result.detail = "该词不符合学习条件";
    return result;
  }
  if (event_id != 0 && SeenObservationEvent(event_id)) {
    result.ok = true;
    result.duplicate = true;
    for (const auto& row : words_) {
      if (row.text == word) {
        result.typed = row.typed;
        result.selected = row.selected;
        result.persisted = true;
        break;
      }
    }
    const auto pending = pending_.find(word);
    if (!result.persisted && pending != pending_.end()) {
      result.pending = true;
      result.typed = pending->second.count;
    }
    result.detail = "重复输入事件不重复计数";
    return result;
  }

  for (auto it = pending_.begin(); it != pending_.end();) {
    if (now_ms >= it->second.last_seen_ms + kProgrammingVocabularyPendingTtlMs)
      it = pending_.erase(it);
    else
      ++it;
  }

  auto stored = std::find_if(
      words_.begin(), words_.end(),
      [&](const ProgrammingVocabularyWord& row) { return row.text == word; });
  if (stored != words_.end()) {
    const uint32_t before = stored->typed;
    stored->typed = Increment(stored->typed);
    std::string detail;
    if (!Persist(words_, &detail)) {
      stored->typed = before;
      result.detail = detail;
      return result;
    }
    ++revision_;
    if (event_id != 0) RememberObservationEvent(event_id);
    result.ok = true;
    result.accepted = true;
    result.persisted = true;
    result.typed = stored->typed;
    result.selected = stored->selected;
    result.revision = revision_;
    return result;
  }

  auto existing = pending_.find(word);
  const bool had_pending = existing != pending_.end();
  const uint32_t next_count = had_pending ? existing->second.count + 1 : 1;
  if (!had_pending && pending_.size() >= kProgrammingVocabularyMaxPending) {
    auto oldest = pending_.begin();
    for (auto it = pending_.begin(); it != pending_.end(); ++it)
      if (it->second.last_seen_ms < oldest->second.last_seen_ms) oldest = it;
    pending_.erase(oldest);
  }
  if (next_count >= 2) {
    if (words_.size() >= kProgrammingVocabularyMaxStored) {
      result.detail = "个人编程词汇已达到容量上限";
      return result;
    }
    ProgrammingVocabularyWord row;
    row.text = word;
    row.typed = 2;
    row.selected = 0;
    words_.push_back(row);
    std::string detail;
    if (!Persist(words_, &detail)) {
      words_.pop_back();
      result.detail = detail;
      return result;
    }
    pending_.erase(word);
    ++revision_;
    if (event_id != 0) RememberObservationEvent(event_id);
    result.ok = true;
    result.accepted = true;
    result.persisted = true;
    result.typed = 2;
    result.selected = 0;
    result.revision = revision_;
    return result;
  }
  pending_[word] = Pending{1, now_ms};
  ++revision_;
  if (event_id != 0) RememberObservationEvent(event_id);
  result.ok = true;
  result.accepted = true;
  result.pending = true;
  result.typed = 1;
  result.revision = revision_;
  return result;
}

VocabularyConfirmation ProgrammingVocabularyStore::Confirm(
    const std::string& word, const std::string& query, uint64_t revision,
    uint64_t confirmation_id) {
  VocabularyConfirmation result;
  result.revision = revision_;
  if (!loaded_) {
    result.detail = "编程词汇档案未成功读取";
    return result;
  }
  if (!enabled_) {
    result.detail = "学习编程词汇已关闭";
    return result;
  }
  if (confirmation_id != 0 && SeenConfirmationEvent(confirmation_id)) {
    result.ok = true;
    result.duplicate = true;
    auto row = std::find_if(
        words_.begin(), words_.end(),
        [&](const ProgrammingVocabularyWord& item) { return item.text == word; });
    if (row != words_.end()) {
      result.typed = row->typed;
      result.selected = row->selected;
    }
    result.detail = "重复确认不重复计数";
    return result;
  }
  if (revision != revision_) {
    result.stale = true;
    result.detail = "候选页已过期，请重新输入";
    return result;
  }
  auto stored = std::find_if(
      words_.begin(), words_.end(),
      [&](const ProgrammingVocabularyWord& row) { return row.text == word; });
  if (stored == words_.end()) {
    result.stale = true;
    result.detail = "候选已不存在";
    return result;
  }
  const auto matches = MatchProgrammingVocabulary(
      query, std::vector<ProgrammingVocabularyWord>{*stored}, 0, nullptr);
  if (matches.empty() || matches.front().text != word) {
    result.stale = true;
    result.detail = "候选与原查询不再匹配";
    return result;
  }
  const uint32_t before = stored->selected;
  stored->selected = Increment(stored->selected);
  std::string detail;
  if (!Persist(words_, &detail)) {
    stored->selected = before;
    result.detail = detail;
    return result;
  }
  ++revision_;
  if (confirmation_id != 0) RememberConfirmationEvent(confirmation_id);
  result.ok = true;
  result.counted = true;
  result.typed = stored->typed;
  result.selected = stored->selected;
  result.revision = revision_;
  return result;
}

bool ProgrammingVocabularyStore::Forget(const std::string& word, bool* removed,
                                        std::string* detail) {
  if (removed) *removed = false;
  if (!loaded_) {
    if (detail) *detail = "编程词汇档案未成功读取";
    return false;
  }
  const size_t pending_removed = pending_.erase(word);
  auto it = std::find_if(
      words_.begin(), words_.end(),
      [&](const ProgrammingVocabularyWord& row) { return row.text == word; });
  if (it == words_.end()) {
    if (pending_removed) ++revision_;
    if (removed && pending_removed) *removed = true;
    return true;
  }
  const ProgrammingVocabularyWord old = *it;
  const size_t index = static_cast<size_t>(it - words_.begin());
  words_.erase(it);
  if (!Persist(words_, detail)) {
    words_.insert(words_.begin() + static_cast<std::ptrdiff_t>(index), old);
    return false;
  }
  ++revision_;
  if (removed) *removed = true;
  return true;
}

bool ProgrammingVocabularyStore::Clear(std::string* detail) {
  if (!loaded_) {
    if (detail) *detail = "编程词汇档案未成功读取";
    return false;
  }
  const bool had_pending = !pending_.empty();
  pending_.clear();
  if (words_.empty()) {
    if (had_pending) ++revision_;
    return true;
  }
  std::vector<ProgrammingVocabularyWord> before;
  before.swap(words_);
  if (!Persist(words_, detail)) {
    words_.swap(before);
    return false;
  }
  ++revision_;
  return true;
}

VocabularyQueryResult ProgrammingVocabularyStore::Query(
    const std::string& prefix, size_t page) const {
  VocabularyQueryResult result;
  result.revision = revision_;
  result.enabled = enabled_;
  if (!loaded_) {
    result.detail = "编程词汇档案未成功读取";
    return result;
  }
  if (!enabled_) {
    result.ok = true;
    return result;
  }
  bool more = false;
  result.items = MatchProgrammingVocabulary(prefix, words_, page, &more);
  result.more = more;
  for (size_t p = 0;; ++p) {
    bool page_more = false;
    const auto chunk = MatchProgrammingVocabulary(prefix, words_, p, &page_more);
    result.total += chunk.size();
    if (!page_more) break;
  }
  result.ok = true;
  return result;
}

bool ProgrammingVocabularyStore::List(
    std::vector<ProgrammingVocabularyWord>* out, std::string* detail) const {
  if (!loaded_) {
    if (detail) *detail = "编程词汇档案未成功读取";
    return false;
  }
  if (out) *out = words_;
  return true;
}

}  // namespace autoime
