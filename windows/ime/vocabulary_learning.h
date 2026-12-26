// AutoInput TSF programming-word learning transitions (PLAN-029 T-04).
//
// Pure state and bounded-window predicates; no Win32 reads, settings, IPC or
// clock. The text service reads a bounded window before a physical key is
// applied and verifies the host-applied window later. This class decides
// whether that transition is eligible, expected, or must be discarded.
#ifndef AUTOIME_VOCABULARY_LEARNING_H_
#define AUTOIME_VOCABULARY_LEARNING_H_

#include <cstddef>
#include <string>
#include <vector>

namespace autoime {

struct VocabularyWordWindow {
  std::wstring left;       // up to 66 UTF-16 units before an empty caret
  wchar_t right = 0;       // first unit after caret; 0 means document end
  bool right_known = false;
  bool at_document_start = false;
  bool caret_known = false;  // true only when caret is a reliable local offset
  unsigned long caret = 0;  // host-local offset (Classic Edit); optional
  // The host proved this caret is the anchored location expected after the
  // queued input (same TSF range shifted by the batch delta or Classic offset
  // delta). A batch without a pre-edit position is never evidence.
  bool anchor_valid = false;
};

bool VocabularyAnchorMatches(bool has_range, bool range_matches,
                             bool had_offset, unsigned long before, int delta,
                             const VocabularyWordWindow& after);

class VocabularyLearningState {
 public:
  struct Decision {
    bool schedule = false;  // a host-applied edit still needs verification
  };

  enum class Verification {
    kNone,
    kApplied,        // token grew or shrank, still learning
    kCompletedWord,  // an actual trailing space verified a full eligible word
    kMismatch,       // host edit did not match; state reset, never observe
  };

  // Read the bounded window immediately before the host applies a physical
  // key. `character` is the ASCII word character produced by the key, or 0.
  Decision Press(const VocabularyWordWindow& before, char character,
                bool backspace, bool space);
  // Called after the host has applied the key and the bounded window was read
  // again. On kCompletedWord, observed_word() is the exact original spelling.
  Verification Verify(const VocabularyWordWindow& after);
  // No key is pending: check that an active token is still exactly at the
  // caret with both boundaries intact (duplicate edit notifications, etc.).
  bool StillCurrent(const VocabularyWordWindow& after) const;
  // PLAN-029 TSF path: TSF can call Test without Down and some hosts present a
  // transient selection while inside the key callback. Key notifications are
  // therefore queued as codes (word char, '\b' backspace, ' ' boundary) and
  // verified once against the bounded window after the host has applied the
  // whole batch. On success, state advances to the final active token and
  // completed_words receives each exact spelling terminated by a real space.
  // A malformed/unsupported sequence or a mismatching window resets state and
  // returns false (never partially observes).
  bool ApplyObservedBatch(const VocabularyWordWindow& after,
                          const std::vector<char>& key_codes,
                          std::vector<std::string>* completed_words);
  void Reset();

  bool active() const { return active_; }
  bool pending() const { return pending_; }
  int pending_delta() const { return pending_delta_; }
  const std::string& token() const { return token_; }
  const std::string& observed_word() const { return observed_word_; }

 private:
  VocabularyWordWindow pending_before_;
  std::string token_;
  std::string observed_word_;
  bool active_ = false;
  bool pending_ = false;
  bool pending_boundary_ = false;
  int pending_delta_ = 0;
};

bool VocabularyWindowBoundary(wchar_t character);
bool VocabularyWindowHasToken(const VocabularyWordWindow& window,
                              const std::string& token,
                              bool followed_by_space);
// Frozen observation_emission "engine_disabled" row: this same capability
// predicate gates observation flushing and vocabulary-bearing queries.
bool ProgrammingVocabularyPathEnabled(bool learning_enabled, bool engine_ready,
                                      bool engine_disabled,
                                      bool capability_supported);

}  // namespace autoime

#endif  // AUTOIME_VOCABULARY_LEARNING_H_
