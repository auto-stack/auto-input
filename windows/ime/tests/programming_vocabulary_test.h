#ifndef AUTOIME_PROGRAMMING_VOCABULARY_TEST_H_
#define AUTOIME_PROGRAMMING_VOCABULARY_TEST_H_

#include <string>

// Replays shared/tests/programming-vocabulary.json through the production
// pure vocabulary contract. The caller owns the fixture check/failure totals.
void RunProgrammingVocabularyContract(const std::string& corpus_path,
                                      int* checks, int* failures);
// Exercises the owner-side store state machine against an isolated temp file:
// pending, atomic persistence, stale/duplicate confirmation, forget/clear,
// TTL/capacity and failed-write rollback.
void RunProgrammingVocabularyStoreContract(int* checks, int* failures);
// Exercises the pure TSF learning state: bounded start/end, case/spelling,
// separator legality, sensitive/short rejection, backspace, mismatch and the
// completed-word handoff. The host read adapters are tested separately.
void RunVocabularyLearningContract(int* checks, int* failures);

#endif  // AUTOIME_PROGRAMMING_VOCABULARY_TEST_H_
