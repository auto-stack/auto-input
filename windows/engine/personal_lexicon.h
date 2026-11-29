// AutoInput personal Chinese lexicon file (PLAN-003 T-02).
//
// One user-owned rime dictionary in the AutoInput user data dir:
//   <user_dir>\autoime_personal.dict.yaml
//   <text><TAB><standard pinyin syllables><TAB><weight>
//
// The file is a normal rime table, so deployment compiles it and the pinyin
// algebra derives the full, abbreviated and mixed spellings from a single
// record. This class owns only the file format: parse, idempotent add, remove,
// serialize. Writing it through a transaction (write, redeploy, verify recall,
// restore on failure) belongs to the caller that owns the engine - the per-user
// engine owner process - so two hosts can never interleave a save.
//
// The shipped table carries one inert PLACEHOLDER row because librime cannot
// compile an empty table. It is hidden from listing, cannot be added or removed
// by the user, and is re-emitted when the last personal entry goes away.
#ifndef AUTOIME_PERSONAL_LEXICON_H_
#define AUTOIME_PERSONAL_LEXICON_H_

#include <string>
#include <vector>

namespace autoime {

struct PersonalEntry {
  std::string text;
  std::string reading;  // "ao si ta wei"
  double weight = 100.0;
};

class PersonalLexicon {
 public:
  // Reads the current table. A missing file starts from the shipped template
  // (existed() == false). Returns false - with the reason in `error` - when the
  // file exists but cannot be read (P003-F2): the caller must then abort
  // without writing, because there are no previous bytes to restore.
  bool Load(const std::string& user_dir, std::string* error);

  const std::string& path() const { return path_; }
  // Exact bytes the table had when loaded (restore target for a failed save).
  const std::string& original_bytes() const { return original_bytes_; }
  bool existed() const { return existed_; }
  const std::vector<PersonalEntry>& entries() const { return entries_; }

  // Idempotent: the same text+reading is reported through `already_present`
  // instead of being written twice.
  bool Add(const std::string& text, const std::string& reading,
           bool* already_present, std::string* error);
  // Removes one text+reading record only. A missing record is not an error.
  bool Remove(const std::string& text, const std::string& reading, bool* removed,
              std::string* error);

  // Full file text (header + entries + placeholder when empty).
  std::string Serialize() const;
  // Writes Serialize() atomically; the caller then redeploys the engine.
  bool Commit(std::string* error);

  static std::string DefaultFileText();
  static bool IsPlaceholder(const PersonalEntry& entry);

 private:

  std::string path_;
  std::string header_;  // comment block + YAML front matter
  std::string original_bytes_;
  bool existed_ = false;
  std::vector<PersonalEntry> entries_;
};

}  // namespace autoime

#endif  // AUTOIME_PERSONAL_LEXICON_H_
