#include "vocabulary_learning.h"

#include "../../core/programming_vocabulary.h"

namespace autoime {
namespace {

bool Han(wchar_t c) {
  return (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) ||
         (c >= 0xF900 && c <= 0xFAFF);
}

std::wstring WideToken(const std::string& token) {
  return std::wstring(token.begin(), token.end());
}

bool TokenShape(const std::string& token) {
  return IsProgrammingVocabularyTokenPrefix(token);
}

}  // namespace

bool VocabularyWindowBoundary(wchar_t character) {
  return character == 0 || character == L' ' || character == L'\t' ||
         character == L'\r' || character == L'\n' || Han(character);
}

bool VocabularyWindowHasToken(const VocabularyWordWindow& window,
                              const std::string& token,
                              bool followed_by_space) {
  if (token.empty() || token.size() > kProgrammingVocabularyMaxBytes)
    return false;
  const std::wstring wide = WideToken(token);
  const size_t tail = wide.size() + (followed_by_space ? 1 : 0);
  if (window.left.size() < tail) return false;
  if (followed_by_space && window.left.back() != L' ') return false;
  const size_t start = window.left.size() - tail;
  if (window.left.compare(start, wide.size(), wide) != 0) return false;
  if (!window.right_known || !VocabularyWindowBoundary(window.right))
    return false;
  if (start == 0) return window.at_document_start;
  return VocabularyWindowBoundary(window.left[start - 1]);
}

bool VocabularyAnchorMatches(bool has_range, bool range_matches,
                             bool had_offset, unsigned long before, int delta,
                             const VocabularyWordWindow& after) {
  if (has_range) return !after.caret_known && range_matches;
  return had_offset && after.caret_known &&
         static_cast<long long>(before) + delta == after.caret;
}

bool ProgrammingVocabularyPathEnabled(bool learning_enabled, bool engine_ready,
                                      bool engine_disabled,
                                      bool capability_supported) {
  return learning_enabled && engine_ready && !engine_disabled &&
         capability_supported;
}

namespace {

bool WindowEndsWithExpected(const VocabularyWordWindow& window,
                            const std::string& expected) {
  if (expected.empty() ||
      expected.size() >= kProgrammingVocabularyMaxBytes + 2 ||
      window.left.size() < expected.size())
    return false;
  const std::wstring wide = WideToken(expected);
  const size_t start = window.left.size() - wide.size();
  if (window.left.compare(start, wide.size(), wide) != 0) return false;
  if (!window.right_known || !VocabularyWindowBoundary(window.right))
    return false;
  if (start == 0) return window.at_document_start;
  return VocabularyWindowBoundary(window.left[start - 1]);
}

}  // namespace

VocabularyLearningState::Decision VocabularyLearningState::Press(
    const VocabularyWordWindow& before, char character, bool backspace,
    bool space) {
  Decision decision;
  if (pending_) return decision;
  observed_word_.clear();
  const bool start_ok =
      (before.left.empty() && before.at_document_start) ||
      (!before.left.empty() &&
       VocabularyWindowBoundary(before.left.back()));
  const bool right_ok = before.right_known &&
                        VocabularyWindowBoundary(before.right);

  if (!active_) {
    if (!character || backspace || space || !start_ok || !right_ok ||
        !((character >= 'a' && character <= 'z') ||
          (character >= 'A' && character <= 'Z')))
      return decision;
    token_.assign(1, character);
    active_ = true;
    pending_before_ = before;
    pending_ = true;
    pending_boundary_ = false;
    pending_delta_ = 1;
    decision.schedule = true;
    return decision;
  }

  if (!StillCurrent(before)) {
    Reset();
    return decision;
  }
  if (backspace) {
    if (token_.empty()) {
      Reset();
      return decision;
    }
    token_.pop_back();
    if (token_.empty() || !TokenShape(token_)) {
      Reset();
      return decision;
    }
    pending_before_ = before;
    pending_ = true;
    pending_boundary_ = false;
    pending_delta_ = -1;
    decision.schedule = true;
    return decision;
  }
  if (space) {
    if (!IsProgrammingVocabularyWord(token_) ||
        IsSuspectedSensitiveProgrammingWord(token_)) {
      Reset();
      return decision;
    }
    pending_before_ = before;
    pending_ = true;
    pending_boundary_ = true;
    pending_delta_ = 1;
    decision.schedule = true;
    return decision;
  }
  if (!character) {
    Reset();
    return decision;
  }
  std::string next = token_;
  next.push_back(character);
  if (!TokenShape(next)) {
    Reset();
    return decision;
  }
  token_ = std::move(next);
  pending_before_ = before;
  pending_ = true;
  pending_boundary_ = false;
  pending_delta_ = 1;
  decision.schedule = true;
  return decision;
}

VocabularyLearningState::Verification VocabularyLearningState::Verify(
    const VocabularyWordWindow& after) {
  if (!pending_) {
    observed_word_.clear();
    return Verification::kNone;
  }
  const bool complete = pending_boundary_;
  const std::string observed = token_;
  const bool matched =
      active_ && VocabularyWindowHasToken(after, token_, complete);
  bool delta_matches = true;
  if (pending_before_.caret_known && after.caret_known) {
    delta_matches =
        complete ? after.caret == pending_before_.caret + 1
                 : (pending_delta_ < 0
                        ? after.caret + 1 == pending_before_.caret
                        : after.caret == pending_before_.caret + 1);
  }
  if (!matched || !delta_matches) {
    Reset();
    return Verification::kMismatch;
  }
  pending_ = false;
  pending_boundary_ = false;
  pending_delta_ = 0;
  if (complete) {
    observed_word_ = observed;
    active_ = false;
    token_.clear();
    return Verification::kCompletedWord;
  }
  return Verification::kApplied;
}

bool VocabularyLearningState::StillCurrent(
    const VocabularyWordWindow& after) const {
  if (!active_ || token_.empty() || !after.anchor_valid) return false;
  return VocabularyWindowHasToken(after, token_, false);
}

bool VocabularyLearningState::ApplyObservedBatch(
    const VocabularyWordWindow& after, const std::vector<char>& key_codes,
    std::vector<std::string>* completed_words) {
  if (completed_words) completed_words->clear();
  observed_word_.clear();
  if (pending_ || !after.anchor_valid) {
    Reset();
    return false;
  }
  std::string token = active_ ? token_ : std::string();
  std::string stream = token;
  std::vector<std::string> completed;
  for (const char code : key_codes) {
    if (code == '\b') {
      if (token.empty() || stream.empty()) {
        Reset();
        return false;
      }
      token.pop_back();
      stream.pop_back();
      if (!token.empty() && !TokenShape(token)) {
        Reset();
        return false;
      }
    } else if (code == ' ') {
      if (!token.empty()) {
        if (IsProgrammingVocabularyWord(token) &&
            !IsSuspectedSensitiveProgrammingWord(token))
          completed.push_back(token);
        token.clear();
      }
      stream.push_back(' ');
    } else if (code >= 'A' && code <= 'Z' ||
               code >= 'a' && code <= 'z' || code >= '0' && code <= '9' ||
               code == '-' || code == '_') {
      std::string next = token;
      next.push_back(code);
      if (token.empty() &&
          !((code >= 'A' && code <= 'Z') ||
            (code >= 'a' && code <= 'z'))) {
        Reset();
        return false;
      }
      if (!TokenShape(next)) {
        Reset();
        return false;
      }
      token = std::move(next);
      stream.push_back(code);
    } else {
      Reset();
      return false;
    }
  }
  if (!WindowEndsWithExpected(after, stream)) {
    Reset();
    return false;
  }
  token_ = token;
  active_ = !token.empty();
  pending_ = false;
  pending_boundary_ = false;
  pending_delta_ = 0;
  if (completed_words) *completed_words = std::move(completed);
  return true;
}

void VocabularyLearningState::Reset() {
  token_.clear();
  observed_word_.clear();
  active_ = false;
  pending_ = false;
  pending_boundary_ = false;
  pending_delta_ = 0;
  pending_before_ = VocabularyWordWindow{};
}

}  // namespace autoime
