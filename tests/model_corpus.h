#pragma once
// Golden corpora: seeded runs whose every step is hashed, recorded once and checked against that
// recording, so a rewrite that keeps every result passes unchanged. A recording keeps one hex digit
// per step (the top 4 bits of a hash of what the step produced), the steps of one seed as one word,
// words separated by spaces ("-" for a seed without steps), plus one 64-bit hash over every step's
// full data. A run that differs fails with the first seed and step whose digit differs and that
// step's description; the 64-bit hash catches what the digits miss.
// Recording: run the test with IW_CORPUS_PRINT set; it prints the constants to paste instead of
// checking them, e.g. `set IW_CORPUS_PRINT=1 && build\debug\tests.exe model_keys_fuzz`.
#include "model_state_util.h"

#include <stdlib.h>

namespace iw::test_model {

inline u64 corpus_fnv(u64 h, Str s) {
  for (usize i = 0; i < s.len(); i++) {
    h ^= (u8)s.ptr[i];
    h *= 0x100000001b3ull;
  }
  return h;
}

struct Corpus {
  static constexpr u64 kSeed = 0xcbf29ce484222325ull;
  const char* name;  // the stem of the printed constants: k<name>Corpus and k<name>CorpusTotal
  Str want;
  u64 want_total;
  const char* file;
  int line;
  bool print = getenv("IW_CORPUS_PRINT") != nullptr;
  String got;
  u64 total = kSeed;
  usize cursor = 0;
  Str word;
  u32 seed = 0, step = 0, steps = 0;
  String failure;

  Corpus(const char* name, Str want, u64 want_total, const char* file, int line)
      : name(name), want(want), want_total(want_total), file(file), line(line) {}

  void begin_seed() {
    while (cursor < want.len() && want[cursor] == ' ') cursor++;
    usize end = cursor;
    while (end < want.len() && want[end] != ' ') end++;
    word = sub(want, cursor, end - cursor);
    if (word == Str("-")) word = Str();
    cursor = end;
    step = 0;
    if (got.len()) got.append(' ');
  }

  // One step: data is everything the step produced; describe(String&) appends what the step was.
  template<typename F> void add(Str data, F&& describe) {
    u64 h = corpus_fnv(kSeed, data);
    char digit = "0123456789abcdef"[h >> 60];
    total = corpus_fnv(total, data);
    total = corpus_fnv(total, Str("\n", 1));
    got.append(digit);
    if (!print && !failure.len() && (step >= word.len() || word[step] != digit)) {
      failure.appendf("corpus %s: seed %u step %u differs from the recording (digit %c, recorded %c)\n    ", name, seed, step,
                      digit, step < word.len() ? word[step] : '?');
      describe(failure);
    }
    step++;
    steps++;
  }

  void end_seed() {
    if (step == 0) got.append('-');
    if (!print && !failure.len() && step < word.len())
      failure.appendf("corpus %s: seed %u has %u steps, the recording %u", name, seed, step, (u32)word.len());
    seed++;
  }

  // Checks the run against the recording, or prints the recording.
  void finish() {
    if (print) {
      printf("// corpus %s: %u seeds, %u steps\nstatic const char k%sCorpus[] =", name, seed, steps, name);
      Str all = got.str();
      for (usize at = 0; at < all.len();) {
        usize n = min(all.len() - at, (usize)100);
        printf("\n    \"%.*s\"", (int)n, all.ptr + at);
        at += n;
      }
      printf(";\nstatic const u64 k%sCorpusTotal = 0x%016llxull;\n", name, (unsigned long long)total);
      return;
    }
    while (cursor < want.len() && want[cursor] == ' ') cursor++;
    if (!failure.len() && cursor < want.len()) failure.appendf("corpus %s: %u seeds run, the recording has more", name, seed);
    if (!failure.len() && total != want_total)
      failure.appendf("corpus %s: every step digit matches but the full hash differs (0x%016llx, recorded 0x%016llx)", name,
                      (unsigned long long)total, (unsigned long long)want_total);
    if (failure.len()) ::iw::test::fail(file, line, "%s", failure.c_str());
  }
};

// What a state shows, as one line: the document (or "=" when it equals same_as), the selection and
// the stored marks.
inline void corpus_state(String& out, const EditorState& st, const Node* same_as = nullptr) {
  if (same_as && st.doc->eq(same_as)) {
    out.append('=');
  } else {
    json::Writer w{&out};
    node_to_json(w, st.doc.get());
  }
  out.append(' ');
  st.selection.append_string(out);
  if (st.has_stored_marks) {
    out.append(" stored");
    const MarkSet* set = st.stored_marks.get();
    for (u32 i = 0; i < set_count(set); i++) {
      out.append(' ');
      json::Writer w{&out};
      mark_to_json(w, (*set)[i]);
    }
  }
  out.append('\n');
}

// A step as JSON, written as step_to_json writes it.
inline void corpus_step_json(String& out, const Step& step) {
  json::Writer w{&out};
  step_to_json(w, step);
  out.append('\n');
}

// Where a map (a StepMap or a Mapping) sends every position 0..size with both biases, and what it
// says was deleted around them.
template<typename M> void corpus_map(String& out, const M& map, i32 size) {
  for (i32 pos = 0; pos <= size; pos++) {
    MapResult a = map.map_result(pos, -1), b = map.map_result(pos, 1);
    out.appendf("%d %d %d%d%d%d %d%d%d%d,", a.pos, b.pos, a.deleted(), a.deleted_before(), a.deleted_after(), a.deleted_across(),
                b.deleted(), b.deleted_before(), b.deleted_after(), b.deleted_across());
  }
  out.append('\n');
}

// A step of a transform: its JSON, its inverse's JSON, the document after it and its map.
inline void corpus_step(String& out, const Step& step, const Node* before, const Node* after) {
  corpus_step_json(out, step);
  corpus_step_json(out, step.invert(before));
  json::Writer w{&out};
  node_to_json(w, after);
  out.append('\n');
  corpus_map(out, step.get_map(), before->content_size());
}

// Caret positions: inline content, outside atoms, on grapheme boundaries.
inline void caret_positions(const Node* d, Array<Selection>& out) {
  for (i32 pos = 0; pos <= d->content_size(); pos++) {
    ResolvedPos rp = resolve(d, pos);
    if (!rp.parent()->inline_content() || atom_depth(rp) >= 0) continue;
    i32 off = rp.text_offset();
    if (off > 0) {
      const Node* t = rp.parent()->child(rp.index());
      if (t->is_text() && !is_grapheme_boundary(t->text(), (u32)off)) continue;
    }
    out.push(text_selection(rp));
  }
}

}  // namespace iw::test_model
