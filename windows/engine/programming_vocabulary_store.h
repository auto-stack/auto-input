// AutoInput profile-owned programming vocabulary store (PLAN-029 T-02).
//
// Durable bytes contain only version, original spelling and aggregate typed /
// selected counts. The first sight of a word lives solely in this owner's
// memory until a second independent handwritten observation arrives. Every
// durable change is atomic; a failed write leaves the readable state intact
// and returns an error without touching the host document.
#ifndef AUTOIME_PROGRAMMING_VOCABULARY_STORE_H_
#define AUTOIME_PROGRAMMING_VOCABULARY_STORE_H_

#include "../../core/programming_vocabulary.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <deque>
#include <string>
#include <vector>

namespace autoime {

struct VocabularyObservation {
  bool ok = false;
  bool accepted = false;   // counted newly (not a duplicate/stale refusal)
  bool duplicate = false;  // same event already handled
  bool pending = false;    // accepted but only remembered in memory
  bool persisted = false;  // a durable row changed
  uint32_t typed = 0;
  uint32_t selected = 0;
  uint64_t revision = 0;
  std::string detail;
};

struct VocabularyConfirmation {
  bool ok = false;
  bool counted = false;
  bool stale = false;
  bool duplicate = false;
  uint32_t typed = 0;
  uint32_t selected = 0;
  uint64_t revision = 0;
  std::string detail;
};

struct VocabularyQueryResult {
  bool ok = false;
  bool enabled = false;
  bool more = false;
  uint64_t revision = 0;
  size_t total = 0;
  std::vector<ProgrammingVocabularyCandidate> items;
  std::string detail;
};

class ProgrammingVocabularyStore {
 public:
  ProgrammingVocabularyStore() = default;

  static std::string PathForUserDir(const std::string& user_dir);
  // A fresh owner seeds a process-private nonce so a page held across an owner
  // restart can never collide with the next process's revision by accident.
  bool Load(const std::string& user_dir, std::string* detail = nullptr,
            uint64_t process_nonce = 0);
  bool loaded() const { return loaded_; }
  const std::string& path() const { return path_; }
  const std::vector<ProgrammingVocabularyWord>& words() const { return words_; }
  uint64_t revision() const { return revision_; }
  bool enabled() const { return enabled_; }
  void SetEnabled(bool enabled);
  void ResetPendingForTest() { pending_.clear(); }
  size_t pending_count() const { return pending_.size(); }
  uint64_t pending_expiry_ms(const std::string& word) const;

  // Count one complete, independently handwritten token. Event ids make the
  // duplicate callback/retry path idempotent for the recent bounded window.
  VocabularyObservation Observe(const std::string& word, uint64_t event_id,
                                uint64_t now_ms);
  // Count one selection only when the page still names the current revision,
  // the query still selects this exact spelling, and the confirmation id is
  // new. No query page is reordered by this call.
  VocabularyConfirmation Confirm(const std::string& word,
                                 const std::string& query, uint64_t revision,
                                 uint64_t confirmation_id);
  bool Forget(const std::string& word, bool* removed = nullptr,
              std::string* detail = nullptr);
  bool Clear(std::string* detail = nullptr);
  VocabularyQueryResult Query(const std::string& prefix, size_t page) const;
  bool List(std::vector<ProgrammingVocabularyWord>* out,
            std::string* detail = nullptr) const;

 private:
  struct Pending {
    uint32_t count = 0;
    uint64_t last_seen_ms = 0;
  };
  bool Persist(const std::vector<ProgrammingVocabularyWord>& words,
               std::string* detail) const;
  void RememberObservationEvent(uint64_t event_id);
  bool SeenObservationEvent(uint64_t event_id) const;
  void RememberConfirmationEvent(uint64_t confirmation_id);
  bool SeenConfirmationEvent(uint64_t confirmation_id) const;

  std::string path_;
  bool loaded_ = false;
  bool enabled_ = false;
  uint64_t revision_ = 1;
  std::vector<ProgrammingVocabularyWord> words_;
  std::map<std::string, Pending> pending_;
  std::deque<uint64_t> observation_events_;
  std::deque<uint64_t> confirmation_events_;
};

}  // namespace autoime

#endif  // AUTOIME_PROGRAMMING_VOCABULARY_STORE_H_
