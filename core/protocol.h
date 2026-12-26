// AutoIME shared-engine IPC protocol (PLAN-078 T-02, extracted to core/ in PLAN-021).
//
// One per-user engine process owns librime and the writable user dictionary;
// platform clients (TSF DLL on Windows, Fcitx 5 addon on Linux, deploy/manager
// tools) talk to it over a local transport (named pipe on Windows, Unix domain
// socket on Linux). Messages are length-prefixed frames:
//
//   [Header][payload]
//
// Every request carries the engine session it targets (0 when it applies to
// the connection instead). Strings are length-prefixed UTF-8; UTF-16 text on
// Windows is length-prefixed UTF-16LE code units. The protocol is versioned in
// the frame header: the owner rejects a client whose header version differs,
// and the client keeps retrying or starts its own owner after an upgrade.
#ifndef AUTOIME_CORE_PROTOCOL_H_
#define AUTOIME_CORE_PROTOCOL_H_

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace autoime {
namespace ipc {

constexpr uint32_t kMagic = 0x41494D45;  // 'AIME'
// PLAN-003/PLAN-004: v2 adds the desktop entry, the personal lexicon
// transaction and the user settings read/write.
constexpr uint16_t kProtocolVersion = 3;  // PLAN-010 segment snapshot and actions.
constexpr size_t kMaxPayload = 4u << 20;  // 4 MiB, one whole snapshot
constexpr uint32_t kCapabilityPhraseApply = 1u << 0;
constexpr uint32_t kCapabilityDictionaryApply = 1u << 1;
constexpr uint32_t kCapabilityEnglishCandidates = 1u << 2;
constexpr uint32_t kCapabilityOfflineLookup = 1u << 3;
constexpr uint32_t kCapabilityAiCandidateRead = 1u << 4;
constexpr uint32_t kCapabilityNeuralRank = 1u << 5;
// PLAN-029: separate personal programming vocabulary IPC and its settings tail.
constexpr uint32_t kCapabilityProgrammingVocabulary = 1u << 6;
#ifdef _WIN32
constexpr wchar_t kPipePrefix[] = L"\\\\.\\pipe\\autoime-engine-";
constexpr wchar_t kMutexPrefix[] = L"Local\\AutoIME.Engine.";
#endif

enum class Op : uint16_t {
  kHello = 1,        // client: {u32 pid}; version lives in the header
  kHelloReply,       // server: {i32 ok, str engine_version, str resources}
  kCreateSession,    // client: {}
  kCreateSessionReply,  // server: {i32 ok, u64 session}
  kDestroySession,   // client: {}
  kKey,              // client: {i32 keysym, i32 mods}; server: {i32 consumed}
  kContext,          // client: {}; server: snapshot
  kStatus,           // server: {i32 ascii, i32 disabled}
  kSetOption,        // client: {str name, i32 value}
  kSelect,           // client: {i32 page_index, u64 version}; server: {i32 ok}
  kCommit,           // server: {i32 has_commit, str text_utf8, u64 token}
  kClear,            // client: {}
  kPing,             // server: {u64 server_tick_ms}
  kShutdown,         // client: {}; server acknowledges then exits
  kBye,              // client: connection closes
  // PLAN-078 T-02 confirmation contract: the engine learns when a candidate is
  // confirmed; the client reports whether the host applied the commit text.
  // A failed host edit is compensated with kForget so the learned entry is
  // removed again (V-03 "宿主提交失败不计入").
  kConfirm,          // client: {u64 token, u8 accepted}; server: {i32 ok}
  kForget,           // client: {str code, str text}; server: {i32 ok}
  // Owner-side redeploy (install/upgrade and manager transactions): a second
  // process must not replace files the owner has mapped.
  kDeploy,           // client: {str resources_dir, str user_data_dir}
                     // server: {i32 ok, i32 fallback, i32 disabled, str schema,
                     //          str version, str detail, str error}
  // PLAN-003/PLAN-004 desktop entry and user data. The owner process hosts the
  // dialogs (it also owns the personal tables), so a host only forwards the
  // request.
  kOpenUi,           // client: {i32 kind}; server: {i32 ok}
                     // kind: 1 = 添加到个人词库, 2 = 输入设置, 3 = 英文短语管理器
                     // ok=0: the owner has no UI thread/window to show it
  kPersonalAdd,      // client: {str text, str reading}
                     // server: {i32 ok, i32 already, str detail}
  kPersonalDelete,   // client: {str text, str reading}  (reading may be empty)
                     // server: {i32 ok, i32 removed, str detail}
  // P003-F12: the owner loads the table and reports a load error instead of
  // answering an empty list.
  kPersonalList,     // client: {}
                     // server: {i32 ok, u32 count, {str text, str reading}*}
                     //     or: {i32 ok=0, str error}
  kSettingsGet,      // client: {}
                     // server: {i32 ok, i32 traditional, i32 full_width,
                     //          i32 ascii_punct, i32 programmer_mode,
                     //          u32 generation}
  kSettingsSet,      // client: {i32 traditional, i32 full_width,
                     //          i32 ascii_punct, i32 programmer_mode}
                     // server: {i32 ok, str detail, u32 generation}
  // PLAN-005: a profile backup/restore must not silently cancel a composition.
  // The manager asks before it stops the owner for the directory copy/swap.
  kProfileBusy,      // client: {}; server: {i32 busy}
  kToggleProgrammerMode,  // client: {}; server: {i32 ok}
  // Only sent to owners advertising kCapabilityPhraseApply in HELLO.
  kPhraseApply,       // client: {str request path, optional str absolute profile}; server: transaction result
  kToggleSegment,     // client: {u64 version}; server: {i32 toggled}
  kForgetLearnedCandidate,  // client: {u64 version, i32 index}; server: {i32 ok}
  kEnglishCandidates,  // {str prefix, u32 page [, u8=1 after capability + field check]}
                       // {u8 more, u32 count, {wstr text}* [, u64 revision, u8 sources[count]]}
  kEmojiFavorite,       // client: {str id, u8 add}; reply: {i32 ok, str favorites}
  kSelectCompleteCandidate,  // same fields as kSelect, rejects a partial span
  // Connection-only; sent only to owners advertising kCapabilityOfflineLookup.
  kLookupOffline,  // client: {u8 kind, str code, u32 page}
                   // server: {u8 ok, u8 more, u32 count, {wstr|str text}*}
  // PLAN-026 F4 assistant: read-only current highlighted candidate coverage.
  // Only sent to owners advertising kCapabilityAiCandidateRead.
  kReadAiCandidate,  // client: {u64 version, i32 highlighted, wstr expected_text}
                     // server: {i32 status (0 unavailable, 1 complete, 2 incomplete, 3 stale, 4 unsupported),
                     //          u64 version, i32 highlighted, i32 page_no, wstr text,
                     //          i32 learned_count, str reading}
  // PLAN-025 optional local neural reranking. All payloads use UTF-8 str (cross-
  // platform). Sent only to owners advertising kCapabilityNeuralRank.
  kNeuralContext,    // client: {u8 clear, str text_utf8}; server: {i32 ok}
  kNeuralPool,       // client: {}; server: pool summary + <=20 covering candidates
  kNeuralSelect,     // client: {u8 action (1 select, 2 forget), u64 version, i32 abs_index,
                     //          i32 end_pos, str text, str reading, str genuine_text}
                     // server: {i32 status (NeuralSelectStatus)}
  kNeuralPinyinMatch,  // client: {str code, str text}; server: {i32 ok, i32 match}
  kNeuralRerankRequest,  // client: {u64 version, u64 client_token}; server: {i32 status, u64 job_id}
  kNeuralRerankPoll,     // client: {u64 job_id, u64 expected_version}
                         // server: {i32 status, double job_ms, double score_ms,
                         //          u32 count, view items..., u8 has_sug, sug item...}
                         // view item: {i32 abs_index, i32 end_pos, str text, str reading, str genuine_text}
  // PLAN-029 independent personal programming vocabulary. Only sent to owners
  // advertising kCapabilityProgrammingVocabulary. Every word/query uses the
  // ASCII grammar in core/programming_vocabulary.h; durable formatting stays
  // private to the owner.
  kVocabularyObserve,  // client: {u64 event_id, str word}
                       // server: {i32 ok, u8 accepted, u8 duplicate, u8 pending,
                       //          u8 persisted, u32 typed, u32 selected,
                       //          u64 revision, str detail}
  kVocabularyQuery,    // client: {str prefix, u32 page}
                       // server: {i32 ok, u8 enabled, u8 more, u64 revision,
                       //          u32 total, u32 count,
                       //          {str text, u32 typed, u32 selected, u64 score, u8 literal}*}
  kVocabularyConfirm,  // client: {str word, str query, u64 revision,
                       //          u64 confirmation_id}
                       // server: {i32 ok, u8 counted, u8 stale, u8 duplicate,
                       //          u32 typed, u32 selected, u64 revision, str detail}
  kVocabularyForget,   // client: {str word}
                       // server: {i32 ok, u8 removed, u64 revision, str detail}
  kVocabularyClear,    // client: {}
                       // server: {i32 ok, u64 revision, str detail}
  kVocabularyList,     // client: {}
                       // server: {i32 ok, u64 revision, u32 count,
                       //          {str text, u32 typed, u32 selected}*}
};

#pragma pack(push, 1)
struct Header {
  uint32_t magic;
  uint16_t version;
  uint16_t op;
  uint32_t payload_len;
  uint32_t reserved;
  uint64_t session;
};
#pragma pack(pop)

static_assert(sizeof(Header) == 24, "unexpected IPC header padding");

// Snapshot wire flags.
constexpr uint8_t kSnapComposing = 1u << 0;
constexpr uint8_t kSnapLastPage = 1u << 1;
// The owner still knows this session. False after an owner-side redeploy
// finalized every session; the client must recreate its session.
constexpr uint8_t kSnapSessionOk = 1u << 2;
constexpr uint8_t kSnapSegmentAvailable = 1u << 3;
constexpr uint8_t kSnapSegmentLocal = 1u << 4;
constexpr uint8_t kSnapCanForget = 1u << 5;

class Writer {
 public:
  void U8(uint8_t v) { data_.push_back(static_cast<char>(v)); }
  void I32(int32_t v) { Raw(&v, sizeof(v)); }
  void U32(uint32_t v) { Raw(&v, sizeof(v)); }
  void U64(uint64_t v) { Raw(&v, sizeof(v)); }
  void Double(double v) { Raw(&v, sizeof(v)); }
  void Bytes(const void* p, size_t n) { Raw(p, n); }
  void Str(const std::string& s) {
    U32(static_cast<uint32_t>(s.size()));
    if (!s.empty()) Raw(s.data(), s.size());
  }
#ifdef _WIN32
  void WStr(const std::wstring& s) {
    U32(static_cast<uint32_t>(s.size()));
    if (!s.empty()) Raw(s.data(), s.size() * sizeof(wchar_t));
  }
#endif
  const std::string& data() const { return data_; }
  std::string take() { return std::move(data_); }

 private:
  void Raw(const void* p, size_t n) {
    data_.append(static_cast<const char*>(p), n);
  }
  std::string data_;
};

class Reader {
 public:
  Reader(const char* data, size_t size) : data_(data), size_(size) {}
  bool U8(uint8_t* v) { return Take(v, sizeof(*v)); }
  bool I32(int32_t* v) { return Take(v, sizeof(*v)); }
  bool U32(uint32_t* v) { return Take(v, sizeof(*v)); }
  bool U64(uint64_t* v) { return Take(v, sizeof(*v)); }
  bool Double(double* v) { return Take(v, sizeof(*v)); }
  bool Str(std::string* s) {
    uint32_t n = 0;
    if (!U32(&n) || !Room(n)) return false;
    s->assign(data_ + pos_, n);
    pos_ += n;
    return true;
  }
#ifdef _WIN32
  bool WStr(std::wstring* s) {
    uint32_t n = 0;
    if (!U32(&n) || !Room(static_cast<size_t>(n) * sizeof(wchar_t))) return false;
    s->assign(reinterpret_cast<const wchar_t*>(data_ + pos_), n);
    pos_ += static_cast<size_t>(n) * sizeof(wchar_t);
    return true;
  }
#endif
  size_t remaining() const { return size_ - pos_; }

 private:
  template <typename T>
  bool Take(T* out, size_t n) {
    if (!Room(n)) return false;
    std::memcpy(out, data_ + pos_, n);
    pos_ += n;
    return true;
  }
  bool Room(size_t n) const { return pos_ + n <= size_; }

  const char* data_;
  size_t size_;
  size_t pos_ = 0;
};

}  // namespace ipc
}  // namespace autoime

#endif  // AUTOIME_CORE_PROTOCOL_H_
