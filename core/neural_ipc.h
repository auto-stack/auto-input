// PLAN-025 shared wire codec for optional neural IPC payloads (UTF-8 str only).
#ifndef AUTOIME_CORE_NEURAL_IPC_H_
#define AUTOIME_CORE_NEURAL_IPC_H_

#include "neural_job.h"
#include "protocol.h"

namespace autoime {
namespace neural_ipc {

inline void WritePoolItem(ipc::Writer* w, const PoolCandidate& c) {
  w->I32(c.abs_index);
  w->I32(c.end_pos);
  w->I32(c.start_pos);
  w->I32(c.learned_count);
  w->U8(c.movable ? 1 : 0);
  w->Str(c.protect_reason);
  w->Str(c.text);
  w->Str(c.genuine_text);
  w->Str(c.reading);
  w->Str(c.genuine_type);
  w->Str(c.outer_type);
  w->Str(c.comment);
}

inline bool ReadPoolItem(ipc::Reader* r, PoolCandidate* c) {
  int32_t abs_i = 0, end_p = -1, start_p = 0, lc = -1;
  uint8_t mv = 0;
  std::string reason, text, gtext, reading, gtype, otype, comment;
  if (!r->I32(&abs_i) || !r->I32(&end_p) || !r->I32(&start_p) || !r->I32(&lc) ||
      !r->U8(&mv) || mv > 1 || !r->Str(&reason) || !r->Str(&text) ||
      !r->Str(&gtext) || !r->Str(&reading) || !r->Str(&gtype) ||
      !r->Str(&otype) || !r->Str(&comment))
    return false;
  c->abs_index = abs_i;
  c->end_pos = end_p;
  c->start_pos = start_p;
  c->learned_count = lc;
  c->movable = mv != 0;
  c->protect_reason = std::move(reason);
  c->text = std::move(text);
  c->genuine_text = std::move(gtext);
  c->reading = std::move(reading);
  c->genuine_type = std::move(gtype);
  c->outer_type = std::move(otype);
  c->comment = std::move(comment);
  return true;
}

inline void WritePoolReply(ipc::Writer* w, const NeuralPool& p) {
  w->I32(static_cast<int32_t>(p.status));
  w->U64(p.version);
  w->I32(p.page_no);
  w->I32(p.highlighted);
  w->I32(p.page_size);
  w->I32(p.input_len);
  w->U32(p.raw_scanned);
  w->Str(p.termination);
  w->U8(p.leader_trusted ? 1 : 0);
  w->U32(p.movable_count);
  w->U32(static_cast<uint32_t>(p.pool.size()));
  for (const auto& item : p.pool) WritePoolItem(w, item);
  w->U32(static_cast<uint32_t>(p.observed.size()));
  for (const auto& obs : p.observed) {
    w->I32(obs.abs_index);
    w->U8(obs.covers_input ? 1 : 0);
    w->Str(obs.text);
    w->Str(obs.reading);
    w->Str(obs.genuine_text);
  }
  w->U8(p.has_leader ? 1 : 0);
  WritePoolItem(w, p.leader);
}

inline bool ReadPoolReply(ipc::Reader* r, NeuralPool* p) {
  int32_t status = 0, page_no = 0, hl = 0, page_size = 5, input_len = 0;
  uint64_t version = 0;
  uint32_t raw_scanned = 0, movable = 0, count = 0, obs_count = 0;
  uint8_t lt = 0;
  std::string term;
  if (!r->I32(&status) || !r->U64(&version) || !r->I32(&page_no) ||
      !r->I32(&hl) || !r->I32(&page_size) || !r->I32(&input_len) ||
      !r->U32(&raw_scanned) || !r->Str(&term) || !r->U8(&lt) || lt > 1 ||
      !r->U32(&movable) || !r->U32(&count) || count > 64)
    return false;
  p->status = static_cast<NeuralPoolStatus>(status);
  p->version = version;
  p->page_no = page_no;
  p->highlighted = hl;
  p->page_size = page_size;
  p->input_len = input_len;
  p->raw_scanned = raw_scanned;
  p->termination = std::move(term);
  p->leader_trusted = lt != 0;
  p->movable_count = movable;
  p->pool.clear();
  p->pool.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    PoolCandidate c;
    if (!ReadPoolItem(r, &c)) return false;
    p->pool.push_back(std::move(c));
  }
  if (!r->U32(&obs_count) || obs_count > 1024) return false;
  p->observed.clear();
  p->observed.reserve(obs_count);
  for (uint32_t i = 0; i < obs_count; ++i) {
    ObservedCandidate obs;
    int32_t abs_i = -1;
    uint8_t cov = 0;
    if (!r->I32(&abs_i) || !r->U8(&cov) || cov > 1 || !r->Str(&obs.text) ||
        !r->Str(&obs.reading) || !r->Str(&obs.genuine_text))
      return false;
    obs.abs_index = abs_i;
    obs.covers_input = cov != 0;
    p->observed.push_back(std::move(obs));
  }
  uint8_t hl_flag = 0;
  PoolCandidate leader;
  if (!r->U8(&hl_flag) || hl_flag > 1 || !ReadPoolItem(r, &leader)) return false;
  p->has_leader = hl_flag != 0;
  p->leader = std::move(leader);
  return r->remaining() == 0;
}

inline void WriteViewItem(ipc::Writer* w, const NeuralViewCandidate& v) {
  w->I32(v.id.abs_index);
  w->I32(v.id.end_pos);
  w->Str(v.id.text);
  w->Str(v.id.reading);
  w->Str(v.id.genuine_text);
  w->U8(v.is_prediction ? 1 : 0);
}

inline bool ReadViewItem(ipc::Reader* r, NeuralViewCandidate* v) {
  int32_t abs_i = 0, end_p = -1;
  uint8_t pred = 0;
  if (!r->I32(&abs_i) || !r->I32(&end_p) || !r->Str(&v->id.text) ||
      !r->Str(&v->id.reading) || !r->Str(&v->id.genuine_text) ||
      !r->U8(&pred) || pred > 1)
    return false;
  v->id.abs_index = abs_i;
  v->id.end_pos = end_p;
  v->id.version = 0;
  v->is_prediction = pred != 0;
  return true;
}

}  // namespace neural_ipc
}  // namespace autoime

#endif  // AUTOIME_CORE_NEURAL_IPC_H_
