// AutoInput personal lexicon transaction and reading resolution (PLAN-003).
//
// Both operations are expressed against a RimeEngine instance so the per-user
// engine owner (which serves the windows and the IPC) and the automated fixture
// run exactly the same code. The caller owns serialization: the owner holds its
// engine mutex, the fixture is single threaded.
//
// Verification contract: before a record is accepted, the written table must
// produce the text through the full pinyin spelling of its reading, and a failed
// deploy or a failed recall restores the previous table and redeploys, so the
// engine never keeps serving a half-applied personal lexicon.
#ifndef AUTOIME_PERSONAL_SERVICE_H_
#define AUTOIME_PERSONAL_SERVICE_H_

#include <string>

#include "../ime/rime_engine.h"
#include "personal_lexicon.h"
#include "personal_reading.h"

namespace autoime {

// Deterministic recall probe: a scratch session with the default output
// preferences, so verification does not depend on the user's 简繁/字宽/标点
// choice (the stored text is what must be recalled).
class RecallProbe {
 public:
  explicit RecallProbe(RimeEngine& engine);
  ~RecallProbe();
  RecallProbe(const RecallProbe&) = delete;
  RecallProbe& operator=(const RecallProbe&) = delete;
  bool ok() const { return session_ != 0; }
  // 1-based position of `target` among the candidates of `keys` (any page).
  int Rank(const std::string& keys, const std::wstring& target);
  // Position of one character among the candidates of a bare syllable code.
  int CharRank(const std::string& code, const std::string& ch);

 private:
  RimeEngine& engine_;
  uintptr_t session_ = 0;
};

// Writes the record, redeploys, verifies the recall; restores on failure.
bool PersonalAdd(RimeEngine& engine, const std::string& text,
                 const std::string& reading, bool* already_present,
                 std::string* detail);
// Removes every record of `text` (optionally of one reading) and redeploys.
bool PersonalDelete(RimeEngine& engine, const std::string& text,
                    const std::string& reading, int* removed,
                    std::string* detail);
// Resolves the readings of `text` with the engine as the oracle.
ReadingResult ResolveReading(RimeEngine& engine, const PinyinReadingSource& source,
                             const std::string& text);

}  // namespace autoime

#endif  // AUTOIME_PERSONAL_SERVICE_H_
