#include "text/bidi.h"

#include "text/bidi_tables.h"

namespace iw::text {

namespace {
namespace bdx {

using C = BidiClass;
constexpr u32 kNone = 0xFFFFFFFF;

bool isolate_init(C c) { return c == C::LRI || c == C::RLI || c == C::FSI; }
bool isolate_control(C c) { return isolate_init(c) || c == C::PDI; }
bool removed(C c) {
  return c == C::LRE || c == C::LRO || c == C::RLE || c == C::RLO || c == C::PDF || c == C::BN;
}
// A neutral or isolate formatting character (NI in rules N1 and N2).
bool neutral(C c) { return c == C::B || c == C::S || c == C::WS || c == C::ON || isolate_control(c); }
// The strong direction a resolved type counts as in rules N0 to N2 (numbers count as R); ON for none.
C strong(C c) {
  if (c == C::L) return C::L;
  if (c == C::R || c == C::AL || c == C::EN || c == C::AN) return C::R;
  return C::ON;
}

// Rules P2 and P3 on [from, to): match holds the matching PDI of each isolate initiator (kNone:
// none, the isolate runs to the end).
u8 first_strong(const C* cls, const u32* match, u32 from, u32 to) {
  for (u32 i = from; i < to; i++) {
    C c = cls[i];
    if (c == C::L) return 0;
    if (c == C::R || c == C::AL) return 1;
    if (c == C::B) return 2;
    if (isolate_init(c)) {
      if (match[i] == kNone || match[i] >= to) return 2;
      i = match[i];
    }
  }
  return 2;
}

// Matching PDIs of isolate initiators and initiators of PDIs (BD9), kNone for the unmatched.
void match_isolates(const C* cls, u32 n, u32* match) {
  ArenaScope scope(scratch());
  u32* stack = arena_array<u32>(scratch(), n + 1);
  u32 sp = 0;
  for (u32 i = 0; i < n; i++) {
    match[i] = kNone;
    C c = cls[i];
    if (isolate_init(c)) {
      stack[sp++] = i;
    } else if (c == C::PDI && sp) {
      u32 open = stack[--sp];
      match[open] = i;
      match[i] = open;
    } else if (c == C::B) {
      sp = 0;  // a paragraph ends every isolate
    }
  }
}

// One isolating run sequence: its characters (paragraph indices, removed ones excluded), level,
// and the types before its start and after its end.
struct Sequence {
  u32* chars;
  u32 len;
  u8 level;
  C sos, eos;
};

// Rules W1 to I2 on a sequence. t: the working types (X1 to X8 already applied), cls: the original
// classes, brackets: optional.
void resolve_sequence(const Sequence& s, C* t, const C* cls, const BidiBracket* brackets, u8* levels) {
  u32* q = s.chars;
  u32 n = s.len;
  C e = (s.level & 1) ? C::R : C::L;  // the embedding direction
  // W1: NSM takes the type before it (ON after an isolate control, sos at the start).
  for (u32 k = 0; k < n; k++) {
    if (t[q[k]] != C::NSM) continue;
    C prev = k ? t[q[k - 1]] : s.sos;
    t[q[k]] = isolate_control(prev) ? C::ON : prev;
  }
  // W2: EN after AL (the last strong type) is AN. W3: AL is R.
  C last = s.sos;
  for (u32 k = 0; k < n; k++) {
    C& c = t[q[k]];
    if (c == C::L || c == C::R || c == C::AL) last = c;
    else if (c == C::EN && last == C::AL) c = C::AN;
  }
  for (u32 k = 0; k < n; k++)
    if (t[q[k]] == C::AL) t[q[k]] = C::R;
  // W4: a single ES between ENs is EN, a single CS between numbers of one type is that type.
  for (u32 k = 1; k + 1 < n; k++) {
    C c = t[q[k]], a = t[q[k - 1]], b = t[q[k + 1]];
    if (c == C::ES && a == C::EN && b == C::EN) t[q[k]] = C::EN;
    else if (c == C::CS && a == b && (a == C::EN || a == C::AN)) t[q[k]] = a;
  }
  // W5: ET runs next to EN are EN.
  for (u32 k = 0; k < n;) {
    if (t[q[k]] != C::ET) {
      k++;
      continue;
    }
    u32 end = k;
    while (end < n && t[q[end]] == C::ET) end++;
    bool en = (k > 0 && t[q[k - 1]] == C::EN) || (end < n && t[q[end]] == C::EN);
    if (en)
      for (u32 j = k; j < end; j++) t[q[j]] = C::EN;
    k = end;
  }
  // W6: the separators and terminators left are ON.
  for (u32 k = 0; k < n; k++) {
    C c = t[q[k]];
    if (c == C::ES || c == C::ET || c == C::CS) t[q[k]] = C::ON;
  }
  // W7: EN after L (the last strong type) is L.
  last = s.sos;
  for (u32 k = 0; k < n; k++) {
    C& c = t[q[k]];
    if (c == C::L || c == C::R) last = c;
    else if (c == C::EN && last == C::L) c = C::L;
  }

  // N0: paired brackets (BD16), resolved in the order of their opening brackets.
  if (brackets) {
    ArenaScope scope(scratch());
    struct Open {
      u32 key, k;
    };
    Open stack[63];
    u32 sp = 0;
    u32* opens = arena_array<u32>(scratch(), n);  // the pairs: opens[p] and closes[p], positions in q
    u32* closes = arena_array<u32>(scratch(), n);
    u32 np = 0;
    for (u32 k = 0; k < n; k++) {
      u32 i = q[k];
      if (t[i] != C::ON || !brackets[i].type) continue;
      if (brackets[i].type == 1) {
        if (sp == 63) break;  // BD16: stop at a full stack
        stack[sp++] = {brackets[i].key, k};
      } else {
        for (u32 j = sp; j-- > 0;) {
          if (stack[j].key != brackets[i].key) continue;
          opens[np] = stack[j].k;
          closes[np++] = k;
          sp = j;
          break;
        }
      }
    }
    // Sort the pairs by opening position (insertion sort: few pairs, mostly in order).
    for (u32 p = 1; p < np; p++) {
      u32 o = opens[p], c = closes[p], b = p;
      for (; b > 0 && opens[b - 1] > o; b--) {
        opens[b] = opens[b - 1];
        closes[b] = closes[b - 1];
      }
      opens[b] = o;
      closes[b] = c;
    }
    for (u32 p = 0; p < np; p++) {
      u32 open = opens[p], close = closes[p];
      bool same = false, opposite = false;
      for (u32 k = open + 1; k < close; k++) {
        C d = strong(t[q[k]]);
        if (d == e) {
          same = true;
          break;
        }
        if (d != C::ON) opposite = true;
      }
      C to;
      if (same) {
        to = e;
      } else if (opposite) {
        C before = s.sos;
        for (u32 k = open; k-- > 0;) {
          C d = strong(t[q[k]]);
          if (d != C::ON) {
            before = d;
            break;
          }
        }
        to = before != e ? before : e;
      } else {
        continue;
      }
      t[q[open]] = t[q[close]] = to;
      // Marks that followed a bracket (NSM before W1) take its new type.
      for (u32 k = open + 1; k < n && cls[q[k]] == C::NSM; k++) t[q[k]] = to;
      for (u32 k = close + 1; k < n && cls[q[k]] == C::NSM; k++) t[q[k]] = to;
    }
  }

  // N1 and N2: neutral runs take the direction around them when both sides agree, else e.
  for (u32 k = 0; k < n;) {
    if (!neutral(t[q[k]])) {
      k++;
      continue;
    }
    u32 end = k;
    while (end < n && neutral(t[q[end]])) end++;
    C before = k ? strong(t[q[k - 1]]) : s.sos, after = end < n ? strong(t[q[end]]) : s.eos;
    C to = before == after ? before : e;
    for (u32 j = k; j < end; j++) t[q[j]] = to;
    k = end;
  }

  // I1 and I2.
  for (u32 k = 0; k < n; k++) {
    u32 i = q[k];
    C c = t[i];
    u8 l = s.level;
    if (!(l & 1)) {
      if (c == C::R) l += 1;
      else if (c == C::AN || c == C::EN) l += 2;
    } else if (c == C::L || c == C::EN || c == C::AN) {
      l += 1;
    }
    levels[i] = l;
  }
}

// Reverses a[from, to) and b[from, to) together.
template <class A, class B>
void reverse2(A* a, B* b, u32 from, u32 to) {
  for (u32 i = from, j = to; i + 1 < j; i++, j--) {
    swap(a[i], a[j - 1]);
    swap(b[i], b[j - 1]);
  }
}

// Rule L2 on order[0, n) with levels lv[0, n) (permuted along).
void reorder(u32* order, u8* lv, u32 n) {
  u8 hi = 0, lo_odd = 0xFF;
  for (u32 k = 0; k < n; k++) {
    hi = max(hi, lv[k]);
    if (lv[k] & 1) lo_odd = min(lo_odd, lv[k]);
  }
  if (lo_odd == 0xFF) return;  // nothing right to left
  for (u32 level = hi; level >= lo_odd; level--) {
    for (u32 k = 0; k < n;) {
      if (lv[k] < level) {
        k++;
        continue;
      }
      u32 end = k;
      while (end < n && lv[end] >= level) end++;
      reverse2(order, lv, k, end);
      k = end;
    }
  }
}

}  // namespace bdx
}  // namespace

BidiClass char_bidi_class(u32 cp) {
  if (cp >= 0x110000) return BidiClass::L;
  return (BidiClass)ucd::kBidiStage2[(u32)ucd::kBidiStage1[cp >> ucd::kBidiBlockShift] << ucd::kBidiBlockShift |
                                     (cp & ((1u << ucd::kBidiBlockShift) - 1))];
}

u32 char_mirror(u32 cp) {
  u32 lo = 0, hi = IW_COUNT(ucd::kMirror);
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (ucd::kMirror[mid][0] < cp) lo = mid + 1;
    else hi = mid;
  }
  return lo < IW_COUNT(ucd::kMirror) && ucd::kMirror[lo][0] == cp ? ucd::kMirror[lo][1] : 0;
}

BidiBracket char_bracket(u32 cp) {
  u32 lo = 0, hi = IW_COUNT(ucd::kBrackets);
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (ucd::kBrackets[mid].cp < cp) lo = mid + 1;
    else hi = mid;
  }
  if (lo == IW_COUNT(ucd::kBrackets) || ucd::kBrackets[lo].cp != cp) return {};
  const ucd::Bracket& b = ucd::kBrackets[lo];
  u32 key = b.type == 1 ? b.cp : b.pair;
  if (key == 0x2329) key = 0x3008;  // canonical equivalents (U+2329 decomposes to U+3008)
  return {key, b.type};
}

u8 bidi_first_strong(const BidiClass* cls, u32 n) {
  ArenaScope scope(scratch());
  u32* match = arena_array<u32>(scratch(), max(n, 1u));
  bdx::match_isolates(cls, n, match);
  return bdx::first_strong(cls, match, 0, n);
}

u8 bidi_resolve(const BidiClass* cls, const BidiBracket* brackets, u32 n, u8 para_level, u8* levels) {
  using namespace bdx;
  ArenaScope scope(scratch());
  Arena& a = scratch();
  u32* match = arena_array<u32>(a, max(n, 1u));
  match_isolates(cls, n, match);
  u8 para = para_level;
  if (para == kBidiAuto) para = first_strong(cls, match, 0, n) == 1 ? 1 : 0;
  para &= 1;

  // X1 to X8: explicit levels and overrides.
  C* t = arena_array<C>(a, max(n, 1u));
  struct Entry {
    u8 level;
    u8 override;  // 0 none, 1 L, 2 R
    bool isolate;
  };
  Entry stack[kBidiMaxDepth + 2];
  u32 sp = 0;
  stack[sp++] = {para, 0, false};
  u32 overflow_isolate = 0, overflow_embed = 0, valid_isolate = 0;
  auto apply = [&](u32 i) {  // the current embedding level, and the override's type
    const Entry& top = stack[sp - 1];
    levels[i] = top.level;
    if (top.override) t[i] = top.override == 1 ? C::L : C::R;
  };
  for (u32 i = 0; i < n; i++) {
    C c = cls[i];
    t[i] = c;
    switch (c) {
      case C::RLE:
      case C::LRE:
      case C::RLO:
      case C::LRO: {
        u8 cur = stack[sp - 1].level;
        bool rtl = c == C::RLE || c == C::RLO;
        u8 next = rtl ? (u8)((cur + 1) | 1) : (u8)((cur + 2) & ~1u);
        if (next <= kBidiMaxDepth && !overflow_isolate && !overflow_embed)
          stack[sp++] = {next, (u8)(c == C::LRO ? 1 : c == C::RLO ? 2 : 0), false};
        else if (!overflow_isolate)
          overflow_embed++;
        levels[i] = cur;
        break;
      }
      case C::RLI:
      case C::LRI:
      case C::FSI: {
        apply(i);
        u8 cur = stack[sp - 1].level;
        bool rtl = c == C::RLI;
        if (c == C::FSI) rtl = first_strong(cls, match, i + 1, match[i] == kNone ? n : match[i]) == 1;
        u8 next = rtl ? (u8)((cur + 1) | 1) : (u8)((cur + 2) & ~1u);
        if (next <= kBidiMaxDepth && !overflow_isolate && !overflow_embed) {
          valid_isolate++;
          stack[sp++] = {next, 0, true};
        } else {
          overflow_isolate++;
        }
        break;
      }
      case C::PDI:
        if (overflow_isolate) {
          overflow_isolate--;
        } else if (valid_isolate) {
          overflow_embed = 0;
          while (!stack[sp - 1].isolate) sp--;
          sp--;
          valid_isolate--;
        }
        apply(i);
        break;
      case C::PDF:
        if (overflow_isolate) {
        } else if (overflow_embed) {
          overflow_embed--;
        } else if (!stack[sp - 1].isolate && sp >= 2) {
          sp--;
        }
        levels[i] = stack[sp - 1].level;
        break;
      case C::B:  // X8: a paragraph separator ends every embedding, override and isolate
        levels[i] = para;
        sp = 1;
        overflow_isolate = overflow_embed = valid_isolate = 0;
        break;
      case C::BN:
        levels[i] = stack[sp - 1].level;
        break;
      default:
        apply(i);
        break;
    }
  }

  // X9: what remains, idx (paragraph order); pos: each character's place in idx. emb keeps the
  // embedding levels (levels receives the resolved ones sequence by sequence).
  u32* idx = arena_array<u32>(a, max(n, 1u));
  u32* pos = arena_array<u32>(a, max(n, 1u));
  u8* emb = arena_array<u8>(a, max(n, 1u));
  u32 m = 0;
  for (u32 i = 0; i < n; i++) {
    emb[i] = levels[i];
    pos[i] = kNone;
    if (removed(cls[i])) continue;
    pos[i] = m;
    idx[m++] = i;
  }
  // X10: level runs (run_start[r] is the idx position of run r's first character), then isolating
  // run sequences chained from isolate initiators to their matching PDIs.
  u32* run_start = arena_array<u32>(a, m + 1);
  u32* run_of = arena_array<u32>(a, max(m, 1u));  // idx position -> run
  u32 runs = 0;
  for (u32 k = 0; k < m; k++) {
    if (k == 0 || emb[idx[k]] != emb[idx[k - 1]]) run_start[runs++] = k;
    run_of[k] = runs - 1;
  }
  run_start[runs] = m;
  bool* used = arena_array<bool>(a, max(runs, 1u));
  for (u32 r = 0; r < runs; r++) used[r] = false;
  u32* seq = arena_array<u32>(a, max(m, 1u));
  for (u32 r0 = 0; r0 < runs; r0++) {
    if (used[r0]) continue;  // a run an earlier sequence continued into (from an isolate initiator)
    Sequence s;
    s.chars = seq;
    s.len = 0;
    u32 r = r0;
    for (;;) {
      used[r] = true;
      for (u32 k = run_start[r]; k < run_start[r + 1]; k++) seq[s.len++] = idx[k];
      u32 tail = idx[run_start[r + 1] - 1];
      if (!isolate_init(cls[tail]) || match[tail] == kNone) break;
      u32 next = run_of[pos[match[tail]]];
      if (next <= r || used[next]) break;
      r = next;
    }
    s.level = emb[seq[0]];
    u32 head = seq[0], tail = seq[s.len - 1];
    u8 before = pos[head] > 0 ? emb[idx[pos[head] - 1]] : para;
    u8 after = para;
    if (!isolate_init(cls[tail]) && pos[tail] + 1 < m) after = emb[idx[pos[tail] + 1]];
    s.sos = (max(s.level, before) & 1) ? C::R : C::L;
    s.eos = (max(s.level, after) & 1) ? C::R : C::L;
    resolve_sequence(s, t, cls, brackets, levels);
  }
  for (u32 i = 0; i < n; i++)
    if (removed(cls[i])) levels[i] = kBidiRemoved;
  return para;
}

void bidi_line_levels(const BidiClass* cls, u32 from, u32 to, u8 para_level, u8* levels) {
  using namespace bdx;
  // Whitespace, isolate controls and removed characters before i get the paragraph level.
  auto trailing = [&](u32 i) {
    while (i > from) {
      C c = cls[i - 1];
      if (c != C::WS && !isolate_control(c) && !removed(c)) break;
      i--;
      if (!removed(c)) levels[i] = para_level;
    }
  };
  for (u32 i = from; i < to; i++) {
    C c = cls[i];
    if (c != C::S && c != C::B) continue;
    levels[i] = para_level;
    trailing(i);
  }
  trailing(to);
}

u32 bidi_reorder(const u8* levels, u32 n, u32* order) {
  ArenaScope scope(scratch());
  u8* lv = arena_array<u8>(scratch(), max(n, 1u));
  u32 k = 0;
  for (u32 i = 0; i < n; i++) {
    if (levels[i] == kBidiRemoved) continue;
    order[k] = i;
    lv[k++] = levels[i];
  }
  bdx::reorder(order, lv, k);
  return k;
}

void bidi_reorder_runs(const u8* levels, u32 n, u32* order) {
  ArenaScope scope(scratch());
  u8* lv = arena_array<u8>(scratch(), max(n, 1u));
  for (u32 i = 0; i < n; i++) {
    order[i] = i;
    lv[i] = levels[i];
  }
  bdx::reorder(order, lv, n);
}

}  // namespace iw::text
