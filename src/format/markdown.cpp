// Markdown parser (see markdown.h).
//
// Blocks: each line walks the stack of open blocks (block quotes, lists and items match their
// markers or indentation), then tries to open new blocks, then lands in the deepest one. A leaf
// keeps its lines as ranges of the input; closing it builds its content. Paragraph, heading and
// table cell content becomes a job for the inline pass, which runs once every link reference
// definition is known. A job's content is the input itself when its lines are adjacent there (the
// common case) and an arena copy otherwise (block quote markers, list indentation with tabs,
// escaped table pipes); a segment table maps content offsets back to the input.
//
// Inlines: one scan builds text, code, autolink, raw HTML and break nodes, keeps runs of *, _ and ~
// on a delimiter list and [ / ![ on a bracket stack, then resolves emphasis with the usual
// openers-bottom table so a failed search is never repeated. Mentions, ticket references and the
// extended autolinks are found afterwards in the merged text nodes.
#include "format/markdown.h"
#include "format/markdown_entities.h"
#include "format/markdown_fold.h"
#include "format/markdown_punct.h"

namespace iw::md {

namespace {

constexpr u32 kNone = 0xFFFFFFFFu;
// Internal flag bits, cleared before parse returns.
constexpr u16 kBlankBit = 1 << 15;     // the block's last line was blank (list tightness)
constexpr u16 kVerbatimBit = 1 << 14;  // a text node whose payload is exactly its content bytes

IW_INLINE bool is_sp(u8 c) { return c == ' ' || c == '\t'; }
IW_INLINE bool is_digit(u8 c) { return (unsigned)(c - '0') < 10u; }
IW_INLINE bool is_alpha(u8 c) { return (unsigned)((c | 0x20) - 'a') < 26u; }
IW_INLINE bool is_alnum(u8 c) { return is_digit(c) || is_alpha(c); }
IW_INLINE bool is_lower(u8 c) { return (unsigned)(c - 'a') < 26u; }
IW_INLINE bool is_hex(u8 c) { return is_digit(c) || (unsigned)((c | 0x20) - 'a') < 6u; }
IW_INLINE bool is_punct(u8 c) {
  return (c >= 33 && c <= 47) || (c >= 58 && c <= 64) || (c >= 91 && c <= 96) || (c >= 123 && c <= 126);
}
IW_INLINE u8 to_lower(u8 c) { return (unsigned)(c - 'A') < 26u ? (u8)(c + 32) : c; }
IW_INLINE u32 hex_value(u8 c) { return is_digit(c) ? (u32)(c - '0') : (u32)((c | 0x20) - 'a' + 10); }

bool uni_space(u32 c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == 0xA0 || c == 0x1680 ||
         (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Punctuation and symbols: the Unicode general categories P and S (markdown_punct.h).
bool uni_punct(u32 c) {
  if (c < 0x80) return is_punct((u8)c);
  u32 lo = 0, hi = IW_COUNT(kMarkdownPunct);
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (kMarkdownPunct[mid].last < c) lo = mid + 1;
    else hi = mid;
  }
  return lo < IW_COUNT(kMarkdownPunct) && kMarkdownPunct[lo].first <= c;
}

// ------------------------------------------------------------------------------------------
// Character references

// Decodes the character reference at p (p[0] == '&') into out (8 bytes): a decimal or hexadecimal
// reference, or one of the HTML named references (markdown_entities.h), some of which decode to two
// code points (&ngE; is U+2267 U+0338). Returns the bytes used, 0 when p does not start a known
// reference (&notanentity; stays text).
u32 entity_at(const char* p, usize n, char* out, u32* out_len) {
  if (n < 3) return 0;
  if (p[1] == '#') {
    usize i = 2;
    bool hex = false;
    if (i < n && (p[i] | 0x20) == 'x') {
      hex = true;
      i++;
    }
    usize start = i;
    u32 cp = 0;
    while (i < n && (hex ? is_hex((u8)p[i]) : is_digit((u8)p[i])) && i - start < (hex ? 6u : 7u)) {
      cp = cp * (hex ? 16 : 10) + hex_value((u8)p[i]);
      i++;
    }
    if (i == start || i >= n || p[i] != ';') return 0;
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    *out_len = utf8_encode(cp, out);
    return (u32)i + 1;
  }
  usize i = 1;
  while (i < n && i <= kEntityNameMax && is_alnum((u8)p[i])) i++;
  if (i == 1 || i >= n || p[i] != ';') return 0;
  Str name(p + 1, i - 1);
  usize lo = 0, hi = IW_COUNT(kEntityRefs);
  while (lo < hi) {
    usize mid = (lo + hi) / 2;
    const EntityRef& r = kEntityRefs[mid];
    usize k = min<usize>(r.len, name.len());
    int c = memcmp(kEntityNames + r.name, name.ptr, k);
    if (c == 0) c = r.len < name.len() ? -1 : (r.len > name.len() ? 1 : 0);
    if (c == 0) {
      u32 len = utf8_encode(r.cp, out);
      if (r.second) len += utf8_encode(kEntitySecond[r.second - 1], out + len);
      *out_len = len;
      return (u32)i + 1;
    }
    if (c < 0) lo = mid + 1;
    else hi = mid;
  }
  return 0;
}

// What clean() does besides dropping the indentation that follows a line break.
enum : u32 {
  kDecode = 1,        // backslash escapes and character references
  kBreakToSpace = 2,  // line breaks become spaces (code spans)
};

// raw itself when nothing changes, else a cleaned copy in the arena. Only a named reference of five
// bytes or more can decode one byte longer (&nGt; is six bytes), so a fifth more room is enough.
Str clean(Arena& a, Str raw, u32 mode) {
  bool need = false;
  for (usize i = 0; i < raw.len() && !need; i++) {
    char c = raw[i];
    need = c == '\n' || ((mode & kDecode) && (c == '\\' || c == '&'));
  }
  if (!need) return raw;
  char* out = arena_array<char>(a, raw.len() + raw.len() / 5);
  usize o = 0;
  for (usize i = 0; i < raw.len();) {
    char c = raw[i];
    if (c == '\n') {
      out[o++] = (mode & kBreakToSpace) ? ' ' : '\n';
      i++;
      while (i < raw.len() && is_sp((u8)raw[i])) i++;
      continue;
    }
    if ((mode & kDecode) && c == '\\' && i + 1 < raw.len() && is_punct((u8)raw[i + 1])) {
      out[o++] = raw[i + 1];
      i += 2;
      continue;
    }
    if ((mode & kDecode) && c == '&') {
      char buf[8];
      u32 len = 0;
      u32 used = entity_at(raw.ptr + i, raw.len() - i, buf, &len);
      if (used) {
        memcpy(out + o, buf, len);
        o += len;
        i += used;
        continue;
      }
    }
    out[o++] = c;
    i++;
  }
  return Str(out, o);
}

// Full Unicode case folding of cp >= 0x80 (markdown_fold.h) into out; returns the code points (1..3).
u32 case_fold(u32 cp, u32 out[3]) {
  u32 lo = 0, hi = IW_COUNT(kFoldExpansions);
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (kFoldExpansions[mid].cp < cp) lo = mid + 1;
    else hi = mid;
  }
  if (lo < IW_COUNT(kFoldExpansions) && kFoldExpansions[lo].cp == cp) {
    const FoldExpansion& x = kFoldExpansions[lo];
    out[0] = x.to[0];
    out[1] = x.to[1];
    out[2] = x.to[2];
    return x.to[2] ? 3 : 2;
  }
  // The last run starting at or before cp.
  lo = 0;
  hi = IW_COUNT(kFoldRuns);
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (kFoldRuns[mid].first <= cp) lo = mid + 1;
    else hi = mid;
  }
  out[0] = cp;
  if (lo) {
    const FoldRun& r = kFoldRuns[lo - 1];
    u32 k = cp - r.first;
    if (k % r.stride == 0 && k / r.stride < r.count) out[0] = (u32)((i32)cp + r.delta);
  }
  return 1;
}

// Link labels match after Unicode case folding (full folding: "SS", "ss", U+00DF and U+1E9E all
// fold to "ss"), with leading and trailing whitespace dropped and inner runs collapsed to a space.
void fold_label(Str s, String* out) {
  out->clear();
  bool space = false;
  for (usize i = 0; i < s.len();) {
    u8 c = (u8)s[i];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      space = true;
      i++;
      continue;
    }
    if (space && out->len()) out->append(' ');
    space = false;
    if (c < 0x80) {
      out->append((char)to_lower(c));
      i++;
      continue;
    }
    u32 cp, folded[3];
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    u32 count = case_fold(cp, folded);
    for (u32 k = 0; k < count; k++) {
      char buf[4];
      out->append(Str(buf, utf8_encode(folded[k], buf)));
    }
  }
}

// ------------------------------------------------------------------------------------------
// Tree helpers

void append_child(Node* parent, Node* c) {
  c->parent = parent;
  c->prev = parent->last_child;
  c->next = nullptr;
  if (parent->last_child) parent->last_child->next = c;
  else parent->first_child = c;
  parent->last_child = c;
}

void unlink(Node* c) {
  if (c->prev) c->prev->next = c->next;
  else if (c->parent) c->parent->first_child = c->next;
  if (c->next) c->next->prev = c->prev;
  else if (c->parent) c->parent->last_child = c->prev;
  c->prev = c->next = nullptr;
  c->parent = nullptr;
}

void insert_after(Node* ref, Node* c) {
  c->parent = ref->parent;
  c->prev = ref;
  c->next = ref->next;
  if (ref->next) ref->next->prev = c;
  else if (ref->parent) ref->parent->last_child = c;
  ref->next = c;
}

// Moves the siblings first..last (inclusive) under parent, which has no children.
void adopt(Node* parent, Node* first, Node* last) {
  if (first->prev) first->prev->next = last->next;
  else if (first->parent) first->parent->first_child = last->next;
  if (last->next) last->next->prev = first->prev;
  else if (first->parent) first->parent->last_child = first->prev;
  first->prev = nullptr;
  last->next = nullptr;
  parent->first_child = first;
  parent->last_child = last;
  for (Node* x = first; x; x = x->next) x->parent = parent;
}

// Replaces node by its children in its parent's list.
void splice_children(Node* node) {
  Node* first = node->first_child;
  if (!first) {
    unlink(node);
    return;
  }
  Node* last = node->last_child;
  Node* parent = node->parent;
  for (Node* x = first; x; x = x->next) x->parent = parent;
  first->prev = node->prev;
  last->next = node->next;
  if (node->prev) node->prev->next = first;
  else parent->first_child = first;
  if (node->next) node->next->prev = last;
  else parent->last_child = last;
  node->first_child = node->last_child = node->prev = node->next = nullptr;
  node->parent = nullptr;
}

bool is_inline_container(Kind k) {
  return k == Kind::Emph || k == Kind::Strong || k == Kind::Strikethrough || k == Kind::Link || k == Kind::Image;
}

// ------------------------------------------------------------------------------------------
// Parser state

struct Line {
  u32 start, end;
  u32 pad;  // columns left of a tab that a container marker consumed in part (code: written as spaces)
};

// Content offset buf maps to input offset src, up to the next segment.
struct Seg {
  u32 buf, src;
};

struct Job {
  Node* block;
  const char* buf;  // the content (the input or an arena copy); the job reads [base, base + len)
  u32 base, len;
  const Seg* segs;
  u32 nsegs;
};

struct LinkDef {
  Str url, title;
};

struct Open {
  Node* node = nullptr;
  u32 depth = 0;           // block quotes and lists from the document down to this block
  u32 content_indent = 0;  // Item: columns of the marker and its padding
  u32 start_line = 0;      // Item
  u32 fence_len = 0;       // fenced CodeBlock
  u32 fence_indent = 0;
  char fence_char = 0;
  u8 html = 0;             // HtmlBlock start condition (1..7)
  Align* aligns = nullptr; // Table
};

struct Delim {
  Node* node;
  u32 prev, next;  // list links; 0 is the head sentinel
  u32 orig, len;   // run length as scanned, and what is left
  char ch;
  bool open, close;
};

struct Bracket {
  Node* node;  // the "[" or "![" text node
  u32 delim;   // last delimiter before it
  u32 after;   // content offset after the bracket
  bool image;
  bool inner;  // another bracket occurs inside (its text cannot be a label)
};

struct Run {
  u32 start, len;
};

struct Parser {
  const char* s = nullptr;
  u32 n = 0;
  Arena* arena = nullptr;
  Options opt;
  Doc* doc = nullptr;

  Array<Open> open;
  Array<Line> lines;  // the open leaf's lines
  Array<Job> jobs;
  HashMap<Str, LinkDef*> defs;
  String label;

  // The current line: [ls, le), the next line starts at next_ls.
  u32 line_no = 0;
  u32 ls = 0, le = 0;
  u32 pos = 0, col = 0;
  bool partial = false;  // pos is a tab of which columns were consumed
  u32 fns = 0, fns_col = 0, indent = 0;
  bool blank = false;

  // Inline scratch, reused by every job.
  Array<Delim> delims;
  Array<Bracket> brackets;
  Array<Run> runs;
  Array<u32> run_next;
  HashMap<u32, u32> run_head;
  // opt.ticket_prefixes as a trie, built once per parse and freed with the parser (never in the
  // caller's arena). Node 0 is the root; a node's children are linked through sibling. Prefixes
  // other than a lowercase letter then lowercase letters, digits and '-' are left out.
  struct PrefixNode {
    u32 child, sibling;
    u8 byte;
    bool end;  // a listed prefix ends here
  };
  Array<PrefixNode> ref_trie;

  void index_ref_prefixes() {
    for (Str p : opt.ticket_prefixes) {
      bool ok = p.len() && is_lower((u8)p[0]);
      for (usize k = 1; ok && k < p.len(); k++) ok = is_lower((u8)p[k]) || is_digit((u8)p[k]) || p[k] == '-';
      if (!ok) continue;
      if (!ref_trie.len) ref_trie.push({});
      u32 node = 0;
      for (usize k = 0; k < p.len(); k++) {
        u32 c = ref_trie[node].child;
        while (c && ref_trie[c].byte != (u8)p[k]) c = ref_trie[c].sibling;
        if (!c) {
          c = ref_trie.len;
          ref_trie.push({0, ref_trie[node].child, (u8)p[k], false});
          ref_trie[node].child = c;
        }
        node = c;
      }
      ref_trie[node].end = true;
    }
  }

  Node* make(Kind k, u32 start, u32 end) {
    Node* x = arena_new<Node>(*arena);
    x->kind = k;
    x->start = start;
    x->end = end;
    doc->nodes++;
    return x;
  }

  // ---- line cursor

  void find_nonspace() {
    u32 i = pos, c = col;
    while (i < le) {
      if (s[i] == ' ') c++;
      else if (s[i] == '\t') c += 4 - c % 4;
      else break;
      i++;
    }
    fns = i;
    fns_col = c;
    indent = c - col;
    blank = i == le;
  }
  void advance_cols(u32 count) {
    while (count > 0 && pos < le) {
      if (s[pos] == '\t') {
        u32 w = 4 - col % 4;
        if (w > count) {
          col += count;
          partial = true;
          return;
        }
        col += w;
        count -= w;
      } else {
        col++;
        count--;
      }
      pos++;
      partial = false;
    }
  }
  void advance_to_nonspace() {
    pos = fns;
    col = fns_col;
    partial = false;
  }
  void advance_bytes(u32 k) {
    pos += k;
    col += k;
    partial = false;
  }
  Line rest_of_line() const {
    if (partial) return {pos + 1, le, 4 - col % 4};
    return {pos, le, 0};
  }

  // ---- blocks

  void run();
  void process_line();
  u32 parent_for(u32 matched, Kind k) const;
  Node* add_block(Kind k, u32 start, u32* matched);
  void close_tip();
  void close_to(u32 len) {
    while (open.len > len) close_tip();
  }
  void finalize_list(Node* list);
  bool finalize_paragraph(Node* para, const Line* ls_, u32 k, u8 heading_level);
  Str literal(const Line* ls_, u32 k) const;
  u32 parse_refdef(const char* b, u32 e, u32 p);
  u32 split_cells(u32 start, u32 end);
  bool table_start(Node* para);
  void table_row(Node* table, const Align* aligns, u32 cols, u32 start, u32 end, bool header);
  void add_job(Node* block, u32 start, u32 end);
  LinkDef* find_def(Str raw_label);

  // ---- inlines

  const Job* cur = nullptr;
  u32 tail = 0;           // last delimiter
  u32 link_floor = 0;     // "[" openers below this index are inactive (a link cannot contain a link)
  u32 angle_until = 0;    // a <destination> starting before this offset is known to be unclosed
  u32 no_comment = kNone; // no "-->" at or after this offset (likewise below)
  u32 no_pi = kNone;
  u32 no_cdata = kNone;
  u32 no_gt = kNone;
  Array<Line> cells;      // table_row scratch
  u32 dest_lo = 0, dest_hi = 0;  // the inline_link memo
  u32 dest_open[32];
  u32 dest_nopen = 0;

  Str prefixed(Str pre, Str t) {
    char* out = arena_array<char>(*arena, pre.len() + t.len());
    memcpy(out, pre.ptr, pre.len());
    memcpy(out + pre.len(), t.ptr, t.len());
    return Str(out, pre.len() + t.len());
  }

  void parse_inlines(const Job& job);
  Node* add_text(u32 a, u32 z);
  void flush(u32* text_start, u32 p);
  u32 find_code_closer(u32 from, u32 r);
  void push_delim(Node* t, char ch, u32 r, bool can_open, bool can_close);
  void process_emphasis(u32 bottom);
  u32 close_bracket(u32 p);
  u32 inline_link(u32 q, Str* url, Str* title);
  u32 angle(u32 p);
  u32 html_inline(u32 p);
  void finish_inlines(const Job& job);
  Node* unwrap(Node* x);
  void merge_children(Node* parent, bool extensions);
  Node* scan_extensions(Node* t);
  Node* insert_piece(Node* after, Kind k, u32 a, u32 z);
};

// The segment that holds content offset off.
u32 seg_index(const Job& j, u32 off) {
  u32 lo = 0, hi = j.nsegs;
  while (hi - lo > 1) {
    u32 mid = (lo + hi) / 2;
    if (j.segs[mid].buf <= off) lo = mid;
    else hi = mid;
  }
  return lo;
}
u32 map_pos(const Job& j, u32 off) {
  const Seg& sg = j.segs[seg_index(j, off)];
  return sg.src + (off - sg.buf);
}

}  // namespace

namespace {

// ------------------------------------------------------------------------------------------
// Scanners shared by blocks and inlines. They read b[p, e) and return the offset after what they
// matched, or 0 / kNone when it does not match.

IW_INLINE bool is_ws(u8 c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

bool in_set(u8 c, const char* set) {
  for (; *set; set++)
    if ((u8)*set == c) return true;
  return false;
}

bool blank_range(const char* b, u32 p, u32 e) {
  for (; p < e; p++)
    if (!is_sp((u8)b[p])) return false;
  return true;
}

u32 skip_sp(const char* b, u32 p, u32 e) {
  while (p < e && is_sp((u8)b[p])) p++;
  return p;
}

u32 skip_ws(const char* b, u32 p, u32 e) {
  while (p < e && is_ws((u8)b[p])) p++;
  return p;
}

// Case-insensitive match of the lowercase word w at b[p].
bool match_ci(const char* b, u32 p, u32 e, Str w) {
  if (p > e || e - p < w.len()) return false;
  for (usize i = 0; i < w.len(); i++)
    if (to_lower((u8)b[p + i]) != (u8)w[i]) return false;
  return true;
}

bool match_at(const char* b, u32 p, u32 e, Str w) { return p <= e && e - p >= w.len() && memcmp(b + p, w.ptr, w.len()) == 0; }

// The first offset >= p where w starts, or kNone.
u32 find_from(const char* b, u32 p, u32 e, Str w) {
  for (; p + w.len() <= e; p++)
    if (b[p] == w[0] && memcmp(b + p, w.ptr, w.len()) == 0) return p;
  return kNone;
}

u32 scan_tag_name(const char* b, u32 p, u32 e) {
  if (p >= e || !is_alpha((u8)b[p])) return 0;
  p++;
  while (p < e && (is_alnum((u8)b[p]) || b[p] == '-')) p++;
  return p;
}

// An open tag at b[p] == '<': name, attributes, optional '/', '>'.
u32 scan_open_tag(const char* b, u32 p, u32 e) {
  u32 i = scan_tag_name(b, p + 1, e);
  if (!i) return 0;
  for (;;) {
    u32 j = skip_ws(b, i, e);
    if (j >= e) return 0;
    if (b[j] == '>') return j + 1;
    if (b[j] == '/') return j + 1 < e && b[j + 1] == '>' ? j + 2 : 0;
    if (j == i) return 0;
    u8 c = (u8)b[j];
    if (!is_alpha(c) && c != '_' && c != ':') return 0;
    j++;
    while (j < e && (is_alnum((u8)b[j]) || in_set((u8)b[j], "_.:-"))) j++;
    i = j;
    u32 k = skip_ws(b, j, e);
    if (k < e && b[k] == '=') {
      k = skip_ws(b, k + 1, e);
      if (k >= e) return 0;
      char q = b[k];
      if (q == '"' || q == '\'') {
        u32 m = k + 1;
        while (m < e && b[m] != q) m++;
        if (m >= e) return 0;
        i = m + 1;
      } else {
        u32 m = k;
        while (m < e && !is_ws((u8)b[m]) && !in_set((u8)b[m], "\"'=<>`")) m++;
        if (m == k) return 0;
        i = m;
      }
    }
  }
}

// A closing tag at b[p] == '<'.
u32 scan_close_tag(const char* b, u32 p, u32 e) {
  if (p + 1 >= e || b[p + 1] != '/') return 0;
  u32 i = scan_tag_name(b, p + 2, e);
  if (!i) return 0;
  i = skip_ws(b, i, e);
  return i < e && b[i] == '>' ? i + 1 : 0;
}

// Link destination at b[p]: <...> or raw with balanced parentheses. Returns the offset after it
// (a raw destination may be empty) or kNone; *stop is where an unclosed <... gave up.
u32 scan_dest(const char* b, u32 p, u32 e, Str* dest, u32* stop) {
  if (p < e && b[p] == '<') {
    u32 j = p + 1;
    while (j < e && b[j] != '>' && b[j] != '\n' && b[j] != '<')
      j += (b[j] == '\\' && j + 1 < e && is_punct((u8)b[j + 1])) ? 2 : 1;
    if (j >= e || b[j] != '>') {
      *stop = j;
      return kNone;
    }
    *dest = Str(b + p + 1, j - p - 1);
    return j + 1;
  }
  u32 j = p, depth = 0;
  while (j < e) {
    u8 c = (u8)b[j];
    if (c == '\\' && j + 1 < e && is_punct((u8)b[j + 1])) {
      j += 2;
      continue;
    }
    if (c == '(') {
      if (++depth > 32) return kNone;
    } else if (c == ')') {
      if (depth == 0) break;
      depth--;
    } else if (c <= ' ' || c == 0x7F) {
      break;
    }
    j++;
  }
  if (depth) return kNone;
  *dest = Str(b + p, j - p);
  return j;
}

// Link title at b[p]: "...", '...' or (...).
u32 scan_title(const char* b, u32 p, u32 e, Str* title) {
  char close = b[p] == '(' ? ')' : b[p];
  u32 k = p + 1;
  while (k < e && b[k] != close) {
    if (b[k] == '\\' && k + 1 < e && is_punct((u8)b[k + 1])) {
      k += 2;
      continue;
    }
    if (close == ')' && b[k] == '(') return kNone;
    k++;
  }
  if (k >= e) return kNone;
  *title = Str(b + p + 1, k - p - 1);
  return k + 1;
}

// ------------------------------------------------------------------------------------------
// Block starts, on one line [p, e) with s[p] not blank

// A thematic break at p; otherwise *stop is where the scan gave up: no start before it can
// succeed, which keeps "- - - - - x" linear.
bool scan_thematic(const char* s, u32 p, u32 e, u32* stop) {
  char c = s[p];
  if (c != '-' && c != '*' && c != '_') {
    *stop = p + 1;
    return false;
  }
  u32 count = 0;
  for (u32 i = p; i < e; i++) {
    if (s[i] == c) count++;
    else if (!is_sp((u8)s[i])) {
      *stop = i;
      return false;
    }
  }
  *stop = e;
  return count >= 3;
}

// ATX heading: returns the level (0 if none) and the content range.
u8 scan_atx(const char* s, u32 p, u32 e, u32* cs, u32* ce) {
  u32 i = p;
  while (i < e && s[i] == '#' && i - p < 7) i++;
  u32 level = i - p;
  if (level == 0 || level > 6 || (i < e && !is_sp((u8)s[i]))) return 0;
  u32 a = skip_sp(s, i, e), z = e;
  while (z > a && is_sp((u8)s[z - 1])) z--;
  u32 q = z;
  while (q > a && s[q - 1] == '#') q--;
  if (q == a) {
    z = a;
  } else if (q < z && is_sp((u8)s[q - 1])) {
    z = q;
    while (z > a && is_sp((u8)s[z - 1])) z--;
  }
  *cs = a;
  *ce = z;
  return (u8)level;
}

u8 scan_setext(const char* s, u32 p, u32 e) {
  char c = s[p];
  if (c != '=' && c != '-') return 0;
  u32 i = p;
  while (i < e && s[i] == c) i++;
  return blank_range(s, i, e) ? (c == '=' ? 1 : 2) : 0;
}

struct Marker {
  u32 end;
  u32 number;
  char delim;
  bool ordered;
};

bool scan_marker(const char* s, u32 p, u32 e, Marker* m) {
  u8 c = (u8)s[p];
  if (c == '-' || c == '+' || c == '*') {
    m->delim = (char)c;
    m->ordered = false;
    m->number = 0;
    p++;
  } else if (is_digit(c)) {
    u32 i = p, v = 0;
    while (i < e && is_digit((u8)s[i]) && i - p < 9) v = v * 10 + (u32)(s[i++] - '0');
    if (i >= e || (s[i] != '.' && s[i] != ')')) return false;
    m->delim = s[i];
    m->ordered = true;
    m->number = v;
    p = i + 1;
  } else {
    return false;
  }
  if (p < e && !is_sp((u8)s[p])) return false;
  m->end = p;
  return true;
}

constexpr Str kHtmlRaw[] = {"script", "pre", "style", "textarea"};
constexpr Str kHtmlBlockTags[] = {
    "address",  "article",    "aside",  "base",    "basefont", "blockquote", "body",     "caption",  "center",
    "col",      "colgroup",   "dd",     "details", "dialog",   "dir",        "div",      "dl",       "dt",
    "fieldset", "figcaption", "figure", "footer",  "form",     "frame",      "frameset", "h1",       "h2",
    "h3",       "h4",         "h5",     "h6",      "head",     "header",     "hr",       "html",     "iframe",
    "legend",   "li",         "link",   "main",    "menu",     "menuitem",   "nav",      "noframes", "ol",
    "optgroup", "option",     "p",      "param",   "search",   "section",    "summary",  "table",    "tbody",
    "td",       "tfoot",      "th",     "thead",   "title",    "tr",         "track",    "ul",
};

bool is_tag(Str tag, Str w) {
  if (tag.len() != w.len()) return false;
  for (usize i = 0; i < w.len(); i++)
    if (to_lower((u8)tag[i]) != (u8)w[i]) return false;
  return true;
}

// HTML block start condition (1..7) at s[p] == '<', 0 if none.
u8 html_block_start(const char* s, u32 p, u32 e, bool can_be_7) {
  if (p + 1 >= e) return 0;
  u32 i = p + 1;
  if (match_at(s, i, e, "!--")) return 2;
  if (s[i] == '?') return 3;
  if (match_at(s, i, e, "![CDATA[")) return 5;
  if (s[i] == '!') return i + 1 < e && is_alpha((u8)s[i + 1]) ? 4 : 0;
  bool closing = s[i] == '/';
  u32 name = closing ? i + 1 : i;
  u32 name_end = scan_tag_name(s, name, e);
  if (!name_end) return 0;
  Str tag(s + name, name_end - name);
  u32 k = name_end;
  bool ends = k >= e || is_sp((u8)s[k]) || s[k] == '>';
  bool raw = false;
  for (Str w : kHtmlRaw) raw = raw || is_tag(tag, w);
  if (raw && !closing && ends) return 1;
  if (ends || (s[k] == '/' && k + 1 < e && s[k + 1] == '>'))
    for (Str w : kHtmlBlockTags)
      if (is_tag(tag, w)) return 6;
  if (!can_be_7 || (raw && !closing)) return 0;
  u32 end = closing ? scan_close_tag(s, p, e) : scan_open_tag(s, p, e);
  return end && blank_range(s, end, e) ? 7 : 0;
}

// Whether the line [p, e) holds the end of an HTML block of start condition 1..5.
bool html_block_end(const char* s, u32 p, u32 e, u8 kind) {
  switch (kind) {
    case 1:
      for (u32 i = p; i + 2 < e; i++)
        if (s[i] == '<' && s[i + 1] == '/')
          for (Str w : kHtmlRaw)
            if (match_ci(s, i + 2, e, w) && i + 2 + w.len() < e && s[i + 2 + w.len()] == '>') return true;
      return false;
    case 2: return find_from(s, p, e, "-->") != kNone;
    case 3: return find_from(s, p, e, "?>") != kNone;
    case 4: return find_from(s, p, e, ">") != kNone;
    case 5: return find_from(s, p, e, "]]>") != kNone;
    default: return false;
  }
}

bool can_contain(Kind parent, Kind child) {
  switch (parent) {
    case Kind::Document:
    case Kind::BlockQuote:
    case Kind::Item: return child != Kind::Item;
    case Kind::List: return child == Kind::Item;
    default: return false;
  }
}

bool ends_blank(const Node* x) {
  while (x) {
    if (x->flags & kBlankBit) return true;
    x = x->kind == Kind::List || x->kind == Kind::Item ? x->last_child : nullptr;
  }
  return false;
}

}  // namespace

// ------------------------------------------------------------------------------------------
// Blocks

void Parser::run() {
  doc->root = make(Kind::Document, 0, n);
  Open root{};
  root.node = doc->root;
  open.push(root);
  u32 p = 0;
  while (p < n) {
    u32 e = p;
    while (e < n && s[e] != '\n' && s[e] != '\r') e++;
    ls = p;
    le = e;
    process_line();
    line_no++;
    p = e < n && s[e] == '\r' && e + 1 < n && s[e + 1] == '\n' ? e + 2 : e + 1;
  }
  close_to(0);
  doc->root->start = 0;
  doc->root->end = n;
}

// The open block that a new block of kind k would go into.
u32 Parser::parent_for(u32 matched, Kind k) const {
  u32 j = matched - 1;
  while (j > 0 && !can_contain(open[j].node->kind, k)) j--;
  return j;
}

// Closes the blocks the line did not match, and the ones that cannot hold k, then opens k.
Node* Parser::add_block(Kind k, u32 start, u32* matched) {
  close_to(*matched);
  while (!can_contain(open.last().node->kind, k)) close_tip();
  Open o{};
  o.depth = open.last().depth + (k == Kind::BlockQuote || k == Kind::List ? 1 : 0);
  o.node = make(k, start, le);
  o.start_line = line_no;
  append_child(open.last().node, o.node);
  for (Open& x : open) x.node->end = le;
  open.push(o);
  *matched = open.len;
  return o.node;
}

void Parser::process_line() {
  pos = ls;
  col = 0;
  partial = false;

  // Match the open blocks against the line's prefix.
  u32 matched = 1;
  for (u32 i = 1; i < open.len; i++) {
    Open& o = open[i];
    Node* b = o.node;
    find_nonspace();
    bool ok = false;
    switch (b->kind) {
      case Kind::BlockQuote:
        if (!blank && indent <= 3 && s[fns] == '>') {
          advance_to_nonspace();
          advance_bytes(1);
          if (pos < le && is_sp((u8)s[pos])) advance_cols(1);
          ok = true;
        }
        break;
      case Kind::Item:
        if (indent >= o.content_indent) {
          advance_cols(o.content_indent);
          ok = true;
        } else if (blank && b->first_child) {
          advance_to_nonspace();
          ok = true;
        }
        break;
      case Kind::CodeBlock:
        if (b->has(kFenced)) {
          if (!blank && indent <= 3 && s[fns] == o.fence_char) {
            u32 k = fns;
            while (k < le && s[k] == o.fence_char) k++;
            if (k - fns >= o.fence_len && blank_range(s, k, le)) {
              for (Open& x : open) x.node->end = le;
              close_to(i);
              return;
            }
          }
          for (u32 k = o.fence_indent; k > 0 && pos < le && is_sp((u8)s[pos]); k--) advance_cols(1);
          ok = true;
        } else if (indent >= 4) {
          advance_cols(4);
          ok = true;
        } else if (blank) {
          advance_to_nonspace();
          ok = true;
        }
        break;
      case Kind::HtmlBlock: ok = !(blank && o.html >= 6); break;
      case Kind::Paragraph:
      case Kind::Table: ok = !blank; break;
      case Kind::List: ok = true; break;
      default: break;
    }
    if (!ok) break;
    matched = i + 1;
  }

  // Open new blocks. A paragraph whose line did not match may continue lazily.
  bool maybe_lazy = open.last().node->kind == Kind::Paragraph;
  bool consumed = false;  // the line has no content left (heading, fence, break, table start)
  u32 thematic_stop = 0;
  for (;;) {
    Kind ck = open[matched - 1].node->kind;
    if (ck == Kind::CodeBlock || ck == Kind::HtmlBlock) break;
    find_nonspace();
    if (blank) break;
    bool indented = indent >= 4;
    u8 c = (u8)s[fns];
    if (!indented && c == '>' && open[parent_for(matched, Kind::BlockQuote)].depth < opt.max_nesting) {
      u32 start = fns;
      advance_to_nonspace();
      advance_bytes(1);
      if (pos < le && is_sp((u8)s[pos])) advance_cols(1);
      add_block(Kind::BlockQuote, start, &matched);
      maybe_lazy = false;
      continue;
    }
    if (!indented && c == '#') {
      u32 cs = 0, ce = 0;
      u8 level = scan_atx(s, fns, le, &cs, &ce);
      if (level) {
        Node* h = add_block(Kind::Heading, fns, &matched);
        h->level = level;
        if (ce > cs) add_job(h, cs, ce);
        consumed = true;
        break;
      }
    }
    if (!indented && (c == '`' || c == '~')) {
      u32 k = fns;
      while (k < le && s[k] == (char)c) k++;
      u32 a = skip_sp(s, k, le), z = le;
      while (z > a && is_sp((u8)s[z - 1])) z--;
      bool ok = k - fns >= 3;
      for (u32 i = a; ok && c == '`' && i < z; i++) ok = s[i] != '`';
      if (ok) {
        u32 fence_indent = indent, fence_len = k - fns;
        Node* cb = add_block(Kind::CodeBlock, fns, &matched);
        cb->flags |= kFenced;
        cb->extra = clean(*arena, Str(s + a, z - a), kDecode);
        Open& o = open.last();
        o.fence_char = (char)c;
        o.fence_len = fence_len;
        o.fence_indent = fence_indent;
        consumed = true;
        break;
      }
    }
    if (!indented && c == '<') {
      u8 kind = html_block_start(s, fns, le, ck != Kind::Paragraph && !maybe_lazy);
      if (kind) {
        add_block(Kind::HtmlBlock, fns, &matched);
        open.last().html = kind;
        break;
      }
    }
    if (!indented && ck == Kind::Paragraph) {
      u8 level = scan_setext(s, fns, le);
      if (level) {
        Node* para = open.last().node;
        open.pop();
        matched--;
        bool ok = finalize_paragraph(para, lines.data, lines.len, level);
        lines.clear();
        if (ok) {
          para->end = le;
          consumed = true;
          break;
        }
        maybe_lazy = false;  // the paragraph held only link reference definitions
        continue;
      }
    }
    if (!indented && fns >= thematic_stop && scan_thematic(s, fns, le, &thematic_stop)) {
      add_block(Kind::ThematicBreak, fns, &matched);
      consumed = true;
      break;
    }
    Marker m{};
    if (!indented && scan_marker(s, fns, le, &m)) {
      bool interrupts = ck == Kind::Paragraph;
      Node* list = ck == Kind::List ? open[matched - 1].node : nullptr;
      bool new_list = !list || list->level != (u8)m.delim;
      bool deny = (interrupts && (blank_range(s, m.end, le) || (m.ordered && m.number != 1))) ||
                  (new_list && open[parent_for(matched, Kind::List)].depth >= opt.max_nesting);
      if (!deny) {
        u32 marker_at = fns, marker_indent = indent;
        advance_to_nonspace();
        advance_bytes(m.end - fns);
        // 1..4 columns of spaces after the marker belong to it; none before the end of the line,
        // or 5 and more (indented code inside the item), count as one.
        u32 save_pos = pos, save_col = col;
        bool save_partial = partial;
        u32 cols = 0;
        while (cols <= 5 && pos < le && is_sp((u8)s[pos])) {
          advance_cols(1);
          cols++;
        }
        u32 padding = m.end - marker_at + cols;
        if (cols >= 5 || cols < 1 || pos >= le) {
          padding = m.end - marker_at + 1;
          pos = save_pos;
          col = save_col;
          partial = save_partial;
          if (cols > 0) advance_cols(1);
        }
        if (new_list) {
          Node* l = add_block(Kind::List, marker_at, &matched);
          l->level = (u8)m.delim;
          l->number = m.number;
          if (m.ordered) l->flags |= kOrdered;
        }
        Node* item = add_block(Kind::Item, marker_at, &matched);
        open.last().content_indent = marker_indent + padding;
        if (opt.gfm && !partial && pos + 3 < le && s[pos] == '[' && s[pos + 2] == ']' &&
            (s[pos + 1] == ' ' || s[pos + 1] == 'x' || s[pos + 1] == 'X') && is_sp((u8)s[pos + 3]) &&
            !blank_range(s, pos + 3, le)) {
          item->flags |= kTask | (s[pos + 1] != ' ' ? kChecked : 0);
          advance_bytes(3);
        }
        maybe_lazy = false;
        continue;
      }
    }
    if (indented && !maybe_lazy) {
      u32 start = pos;
      advance_cols(4);
      add_block(Kind::CodeBlock, start, &matched);
      break;
    }
    if (opt.gfm && !indented && ck == Kind::Paragraph && table_start(open.last().node)) consumed = true;
    break;
  }

  // Blank line bookkeeping for list tightness.
  find_nonspace();
  Open& co = open[matched - 1];
  Node* container = co.node;
  if (blank && container->last_child) container->last_child->flags |= kBlankBit;
  Kind ck = container->kind;
  bool last_blank = blank && ck != Kind::BlockQuote && ck != Kind::Heading && ck != Kind::ThematicBreak &&
                    !(ck == Kind::CodeBlock && container->has(kFenced)) &&
                    !(ck == Kind::Item && !container->first_child && co.start_line == line_no);
  if (last_blank) container->flags |= kBlankBit;
  else container->flags &= (u16)~kBlankBit;
  for (Node* x = container->parent; x; x = x->parent) x->flags &= (u16)~kBlankBit;

  // Add the rest of the line to the deepest block.
  bool content = !blank;
  if (matched < open.len && !blank && open.last().node->kind == Kind::Paragraph) {
    lines.push({fns, le, 0});  // lazy continuation
  } else {
    close_to(matched);
    Open& t = open.last();
    switch (t.node->kind) {
      case Kind::CodeBlock:
        if (!consumed) {
          lines.push(rest_of_line());
          content = content || t.node->has(kFenced);
        }
        break;
      case Kind::HtmlBlock:
        lines.push(rest_of_line());
        if (t.html <= 5 && html_block_end(s, pos, le, t.html)) {
          for (Open& x : open) x.node->end = le;
          close_tip();
          return;
        }
        content = true;
        break;
      case Kind::Paragraph: lines.push({fns, le, 0}); break;
      case Kind::Table:
        if (!consumed) {
          u32 z = le;
          while (z > fns && is_sp((u8)s[z - 1])) z--;
          table_row(t.node, t.aligns, t.node->number, fns, z, false);
        }
        break;
      case Kind::Heading:
      case Kind::ThematicBreak: break;
      default:
        if (!blank && !consumed) {
          add_block(Kind::Paragraph, fns, &matched);
          lines.push({fns, le, 0});
        }
        break;
    }
  }
  if (content)
    for (Open& x : open) x.node->end = le;
}

void Parser::close_tip() {
  Open o = open.last();
  open.pop();
  Node* b = o.node;
  switch (b->kind) {
    case Kind::Paragraph:
      finalize_paragraph(b, lines.data, lines.len, 0);
      lines.clear();
      break;
    case Kind::CodeBlock: {
      u32 k = lines.len;
      if (!b->has(kFenced))
        while (k > 0 && blank_range(s, lines[k - 1].start, lines[k - 1].end)) k--;
      b->text = literal(lines.data, k);
      b->number = k;
      lines.clear();
      break;
    }
    case Kind::HtmlBlock:
      b->text = literal(lines.data, lines.len);
      lines.clear();
      break;
    case Kind::List: finalize_list(b); break;
    default: break;
  }
}

void Parser::finalize_list(Node* list) {
  bool tight = true;
  for (Node* item = list->first_child; item && tight; item = item->next) {
    if ((item->flags & kBlankBit) && item->next) tight = false;
    for (Node* sub = item->first_child; sub && tight; sub = sub->next)
      if ((item->next || sub->next) && ends_blank(sub)) tight = false;
  }
  if (tight) list->flags |= kTight;
}

// Lines joined with '\n': a slice of the input when they are adjacent there, else an arena copy
// (where tabs that a container marker consumed in part become spaces).
Str Parser::literal(const Line* L, u32 k) const {
  if (k == 0) return Str();
  bool adjacent = true;
  usize total = 0;
  for (u32 i = 0; i < k; i++) {
    if (L[i].pad || (i > 0 && (L[i].start != L[i - 1].end + 1 || s[L[i - 1].end] != '\n'))) adjacent = false;
    total += L[i].pad + (L[i].end - L[i].start) + 1;
  }
  if (adjacent) return Str(s + L[0].start, L[k - 1].end - L[0].start);
  char* out = arena_array<char>(*arena, total);
  usize o = 0;
  for (u32 i = 0; i < k; i++) {
    if (i) out[o++] = '\n';
    for (u32 j = 0; j < L[i].pad; j++) out[o++] = ' ';
    memcpy(out + o, s + L[i].start, L[i].end - L[i].start);
    o += L[i].end - L[i].start;
  }
  return Str(out, o);
}

// Paragraph lines become a job once the link reference definitions at their start are taken out.
// With heading_level the paragraph becomes a setext heading. Returns false (and removes the node)
// when nothing is left.
bool Parser::finalize_paragraph(Node* para, const Line* L, u32 k, u8 heading_level) {
  if (k == 0) {
    unlink(para);
    return false;
  }
  bool adjacent = true;
  usize total = 0;
  for (u32 i = 0; i < k; i++) {
    total += (L[i].end - L[i].start) + 1;
    if (i > 0 && adjacent) {
      u32 g = L[i - 1].end;
      if (g >= L[i].start || s[g] != '\n' || g + 1 != L[i].start) adjacent = false;
    }
  }
  Job job{};
  job.block = para;
  if (adjacent) {
    Seg* sg = arena_array<Seg>(*arena, 1);
    sg[0] = {L[0].start, L[0].start};
    job.buf = s;
    job.base = L[0].start;
    job.len = L[k - 1].end - L[0].start;
    job.segs = sg;
    job.nsegs = 1;
  } else {
    char* out = arena_array<char>(*arena, total);
    Seg* sg = arena_array<Seg>(*arena, k);
    u32 o = 0;
    for (u32 i = 0; i < k; i++) {
      if (i) out[o++] = '\n';
      sg[i] = {o, L[i].start};
      memcpy(out + o, s + L[i].start, L[i].end - L[i].start);
      o += L[i].end - L[i].start;
    }
    job.buf = out;
    job.base = 0;
    job.len = o;
    job.segs = sg;
    job.nsegs = k;
  }
  const char* b = job.buf;
  u32 p = job.base, e = job.base + job.len;
  while (p < e && b[p] == '[') {
    u32 q = parse_refdef(b, e, p);
    if (!q) break;
    p = skip_sp(b, q, e);
  }
  while (e > p && is_ws((u8)b[e - 1])) e--;
  if (p >= e) {
    unlink(para);
    return false;
  }
  para->start = map_pos(job, p);
  para->end = map_pos(job, e - 1) + 1;
  job.base = p;
  job.len = e - p;
  if (heading_level) {
    para->kind = Kind::Heading;
    para->level = heading_level;
    para->flags |= kSetext;
  }
  jobs.push(job);
  return true;
}

// A link reference definition at b[p] == '['. Returns the offset after its line, 0 if none.
u32 Parser::parse_refdef(const char* b, u32 e, u32 p) {
  u32 i = p + 1;
  bool nonblank = false;
  while (i < e && b[i] != ']') {
    if (b[i] == '[') return 0;
    if (b[i] == '\\' && i + 1 < e) i++;
    if (!is_ws((u8)b[i])) nonblank = true;
    i++;
    if (i - p - 1 > 999) return 0;
  }
  if (i >= e || !nonblank || i + 1 >= e || b[i + 1] != ':') return 0;
  Str raw_label(b + p + 1, i - p - 1);
  i = skip_sp(b, i + 2, e);
  if (i < e && b[i] == '\n') i = skip_sp(b, i + 1, e);
  if (i >= e) return 0;
  Str dest;
  u32 stop = 0;
  bool angled = b[i] == '<';
  u32 d = scan_dest(b, i, e, &dest, &stop);
  if (d == kNone || (!angled && dest.len() == 0)) return 0;
  if (d < e && !is_ws((u8)b[d])) return 0;
  Str title;
  bool has_title = false;
  u32 end = kNone;
  u32 j = skip_sp(b, d, e);
  if (j < e && b[j] == '\n') j = skip_sp(b, j + 1, e);
  if (j < e && j > d && (b[j] == '"' || b[j] == '\'' || b[j] == '(')) {
    u32 t = scan_title(b, j, e, &title);
    if (t != kNone) {
      u32 k = skip_sp(b, t, e);
      if (k >= e || b[k] == '\n') {
        has_title = true;
        end = k < e ? k + 1 : e;
      }
    }
  }
  if (!has_title) {
    u32 k = skip_sp(b, d, e);
    if (k < e && b[k] != '\n') return 0;
    end = k < e ? k + 1 : e;
  }
  fold_label(raw_label, &label);
  if (!defs.find(label.str())) {
    char* key = arena_array<char>(*arena, label.len());
    memcpy(key, label.str().ptr, label.len());
    LinkDef* def = arena_new<LinkDef>(*arena);
    def->url = clean(*arena, dest, kDecode);
    def->title = has_title ? clean(*arena, title, kDecode) : Str();
    defs.set(Str(key, label.len()), def);
  }
  return end;
}

LinkDef* Parser::find_def(Str raw_label) {
  if (defs.len == 0) return nullptr;
  fold_label(raw_label, &label);
  LinkDef** d = defs.find(label.str());
  return d ? *d : nullptr;
}

// Splits a table line into trimmed cells (in `cells`): pipes separate them, a leading and a
// trailing pipe are optional, and "\|" is a pipe inside a cell.
u32 Parser::split_cells(u32 start, u32 end) {
  cells.clear();
  u32 p = skip_sp(s, start, end), e = end;
  while (e > p && is_sp((u8)s[e - 1])) e--;
  if (p < e && s[p] == '|') p++;
  while (p < e) {
    u32 a = p;
    while (p < e && s[p] != '|') p += (s[p] == '\\' && p + 1 < e && s[p + 1] == '|') ? 2 : 1;
    u32 ca = skip_sp(s, a, p), cz = p;
    while (cz > ca && is_sp((u8)s[cz - 1])) cz--;
    cells.push({ca, cz, 0});
    if (p < e) p++;
  }
  return cells.len;
}

// A GFM table starts when the line is a delimiter row and the paragraph's last line is a header
// row with as many cells. Earlier paragraph lines stay a paragraph.
bool Parser::table_start(Node* para) {
  if (lines.len == 0) return false;
  u32 p = fns, e = le;
  while (e > p && is_sp((u8)s[e - 1])) e--;
  bool pipe = false;
  if (p < e && s[p] == '|') {
    pipe = true;
    p++;
  }
  u32 cols = 0;
  for (u32 q = p;;) {
    q = skip_sp(s, q, e);
    if (q >= e) break;
    if (s[q] == ':') q++;
    u32 d = q;
    while (q < e && s[q] == '-') q++;
    if (q == d) return false;
    if (q < e && s[q] == ':') q++;
    q = skip_sp(s, q, e);
    cols++;
    if (q >= e) break;
    if (s[q] != '|') return false;
    pipe = true;
    q++;
  }
  if (!pipe || cols == 0) return false;
  Line h = lines.last();
  if (split_cells(h.start, h.end) != cols) return false;
  Align* aligns = arena_array<Align>(*arena, cols);
  u32 c = 0;
  for (u32 q = p; c < cols;) {
    q = skip_sp(s, q, e);
    bool left = s[q] == ':';
    if (left) q++;
    while (q < e && s[q] == '-') q++;
    bool right = q < e && s[q] == ':';
    if (right) q++;
    aligns[c++] = left && right ? Align::Center : left ? Align::Left : right ? Align::Right : Align::None;
    q = skip_sp(s, q, e);
    if (q < e && s[q] == '|') q++;
  }
  Node* table = make(Kind::Table, h.start, le);
  table->number = cols;
  insert_after(para, table);
  Open& o = open.last();
  o.node = table;
  o.aligns = aligns;
  finalize_paragraph(para, lines.data, lines.len - 1, 0);
  lines.clear();
  table_row(table, aligns, cols, h.start, h.end, true);
  return true;
}

void Parser::table_row(Node* table, const Align* aligns, u32 cols, u32 start, u32 end, bool header) {
  split_cells(start, end);
  Node* row = make(Kind::TableRow, start, end);
  if (header) row->flags |= kHeader;
  append_child(table, row);
  u32 n = min(cols, cells.len);
  for (u32 c = 0; c < n; c++) {
    Line r = cells[c];
    Node* cell = make(Kind::TableCell, r.start, r.end);
    if (r.end > r.start) add_job(cell, r.start, r.end);
    cell->level = (u8)aligns[c];
    append_child(row, cell);
  }
}

// A one-line job (heading or table cell content); in a table cell "\|" loses its backslash.
void Parser::add_job(Node* block, u32 start, u32 end) {
  u32 esc = 0;
  if (block->kind == Kind::TableCell)
    for (u32 i = start; i + 1 < end; i++)
      if (s[i] == '\\' && s[i + 1] == '|') esc++;
  Job job{};
  job.block = block;
  if (!esc) {
    Seg* sg = arena_array<Seg>(*arena, 1);
    sg[0] = {start, start};
    job.buf = s;
    job.base = start;
    job.len = end - start;
    job.segs = sg;
    job.nsegs = 1;
  } else {
    char* out = arena_array<char>(*arena, end - start - esc);
    Seg* sg = arena_array<Seg>(*arena, esc + 1);
    u32 o = 0, ns = 0;
    sg[ns++] = {0, start};
    for (u32 i = start; i < end; i++) {
      if (s[i] == '\\' && i + 1 < end && s[i + 1] == '|') {
        sg[ns++] = {o, i + 1};
        continue;
      }
      out[o++] = s[i];
    }
    job.buf = out;
    job.base = 0;
    job.len = o;
    job.segs = sg;
    job.nsegs = ns;
  }
  jobs.push(job);
}

// ------------------------------------------------------------------------------------------
// Inlines

namespace {

struct SpecialChars {
  bool on[256];
  constexpr SpecialChars() : on{} {
    for (const char* c = "\n\\`*_~[]!<&"; *c; c++) on[(u8)*c] = true;
  }
};
constexpr SpecialChars kSpecial{};

// The code point that ends before p ('\n' at the start of the content).
u32 cp_before(const char* b, u32 base, u32 p) {
  if (p <= base) return '\n';
  u32 i = p - 1;
  while (i > base && p - i < 4 && ((u8)b[i] & 0xC0) == 0x80) i--;
  u32 cp;
  utf8_decode(b + i, p - i, &cp);
  return cp;
}

u32 cp_at(const char* b, u32 p, u32 e) {
  if (p >= e) return '\n';
  u32 cp;
  utf8_decode(b + p, e - p, &cp);
  return cp;
}

// The number of a ticket reference at b[d] in a text node ending at z and followed by the decoded
// code point `after` (kNone when no text follows): returns its end and sets *value, 0 when there is
// no number, it has a leading zero, does not fit in u32, or runs on into a word ("gh-1a", "gh-1_x",
// "gh-1.2", "gh-1-b", "#1\_x", "#1" before a letter or digit of any script).
u32 ref_number(const char* b, u32 d, u32 z, u32 after, u32* value) {
  if (d >= z || !is_digit((u8)b[d]) || b[d] == '0') return 0;
  u64 v = 0;
  u32 j = d;
  for (; j < z && is_digit((u8)b[j]); j++) {
    v = v * 10 + (u64)(b[j] - '0');
    if (v > 0xFFFFFFFFull) return 0;
  }
  u32 nc = j < z ? cp_at(b, j, z) : after;
  if (nc != kNone) {
    if (nc >= 0x80) {
      if (!uni_space(nc) && !uni_punct(nc)) return 0;
    } else {
      if (is_alnum((u8)nc) || nc == '_' || nc == '@') return 0;
      if ((nc == '-' || nc == '.') && j + 1 < z && (is_digit((u8)b[j + 1]) || is_lower((u8)b[j + 1]))) return 0;
    }
  }
  *value = (u32)v;
  return j;
}

// A GFM extended autolink at b[i] ("www.", "http://", "https://" or "ftp://"): returns its end
// after the trailing punctuation is trimmed, 0 if none.
u32 scan_ext_autolink(const char* b, u32 i, u32 z, bool* www, u32 memo[2]) {
  u32 h;
  if (match_at(b, i, z, "www.")) {
    *www = true;
    h = i;
  } else if (match_at(b, i, z, "http://") || match_at(b, i, z, "https://")) {
    *www = false;
    h = i + (b[i + 4] == 's' ? 8 : 7);
  } else if (match_at(b, i, z, "ftp://")) {
    *www = false;
    h = i + 6;
  } else {
    return 0;
  }
  // The domain: at most 256 bytes, with a dot, and no '_' in its last two segments. Checking it
  // first, and remembering where the last run of domain bytes ended (memo: [start, end)), keeps
  // runs like "_www._www._www." linear.
  u32 d;
  if (memo[0] <= h && h < memo[1]) {
    d = memo[1];
  } else {
    d = h;
    while (d < z && (is_alnum((u8)b[d]) || b[d] == '-' || b[d] == '_' || b[d] == '.' || (u8)b[d] >= 0x80)) d++;
    memo[0] = h;
    memo[1] = d;
  }
  d = min(d, h + 256);
  u32 de = d;
  while (de > h && b[de - 1] == '.') de--;
  u32 dots = 0;
  for (u32 k = de; k > h; k--) {
    if (b[k - 1] == '.' && ++dots == 2) break;
    if (b[k - 1] == '_') return 0;
  }
  if (!dots) return 0;
  u32 end = d;
  while (end < z && !is_ws((u8)b[end]) && b[end] != '<') end++;
  u32 opens = 0, closes = 0;
  for (u32 k = i; k < end; k++) {
    opens += b[k] == '(';
    closes += b[k] == ')';
  }
  while (end > h) {
    u8 c = (u8)b[end - 1];
    if (in_set(c, "?!.,:*_~'\"")) {
      end--;
    } else if (c == ')' && closes > opens) {
      closes--;
      end--;
    } else if (c == ';') {
      u32 k = end - 1;
      while (k > h && is_alnum((u8)b[k - 1])) k--;
      if (k > h && k < end - 1 && b[k - 1] == '&') end = k - 1;
      else break;
    } else {
      break;
    }
  }
  for (u32 k = h, lim = min(de, end); k < lim; k++)
    if (b[k] == '.') return end;
  return 0;
}

}  // namespace

Node* Parser::add_text(u32 a, u32 z) {
  Node* t = make(Kind::Text, a, z);
  t->flags = kVerbatimBit;
  t->text = Str(cur->buf + a, z - a);
  append_child(cur->block, t);
  return t;
}

void Parser::flush(u32* text_start, u32 p) {
  if (p > *text_start) add_text(*text_start, p);
  *text_start = p;
}

// The next backtick run of exactly r at or after from. run_head[r] only moves forward, so all the
// searches of a job together walk each run once.
u32 Parser::find_code_closer(u32 from, u32 r) {
  u32* h = run_head.find(r);
  if (!h) return kNone;
  u32 i = *h;
  while (i != kNone && runs[i].start < from) i = run_next[i];
  *h = i;
  return i == kNone ? kNone : runs[i].start;
}

void Parser::push_delim(Node* t, char ch, u32 r, bool can_open, bool can_close) {
  Delim d{};
  d.node = t;
  d.prev = tail;
  d.orig = d.len = r;
  d.ch = ch;
  d.open = can_open;
  d.close = can_close;
  u32 i = delims.len;
  delims.push(d);
  delims[tail].next = i;
  tail = i;
}

// Matches the delimiters after `bottom` (an index in delims) into emphasis, strong emphasis and
// strikethrough, then drops them. openers_bottom remembers, per kind of closer, below which index
// the search already failed, so every search is linear overall.
void Parser::process_emphasis(u32 bottom) {
  auto remove = [&](u32 i) {
    Delim& d = delims[i];
    delims[d.prev].next = d.next;
    if (d.next) delims[d.next].prev = d.prev;
  };
  u32 openers_bottom[14];
  for (u32& x : openers_bottom) x = bottom;
  u32 ci = delims[bottom].next;
  while (ci) {
    Delim& cd = delims[ci];
    if (!cd.close) {
      ci = cd.next;
      continue;
    }
    u32 cls = cd.ch == '~' ? 12 + (cd.len == 2 ? 1 : 0) : (cd.ch == '_' ? 6 : 0) + (cd.open ? 3 : 0) + cd.orig % 3;
    u32 oi = cd.prev;
    bool found = false;
    while (oi > openers_bottom[cls]) {
      Delim& od = delims[oi];
      if (od.ch == cd.ch && od.open) {
        if (cd.ch == '~') found = od.len == cd.len;
        else found = !((od.close || cd.open) && (od.orig + cd.orig) % 3 == 0 && (od.orig % 3 || cd.orig % 3));
        if (found) break;
      }
      oi = od.prev;
    }
    if (!found) {
      openers_bottom[cls] = cd.prev;
      u32 next = cd.next;
      if (!cd.open) remove(ci);
      ci = next;
      continue;
    }
    Delim& od = delims[oi];
    u32 use = cd.ch == '~' ? cd.len : (cd.len >= 2 && od.len >= 2 ? 2 : 1);
    Node* on = od.node;
    Node* cn = cd.node;
    Kind k = cd.ch == '~' ? Kind::Strikethrough : use == 2 ? Kind::Strong : Kind::Emph;
    Node* em = make(k, on->end - use, cn->start + use);
    em->level = (u8)use;  // delimiter width, for unwrap()
    on->end -= use;
    on->text = Str(on->text.ptr, on->text.len() - use);
    cn->start += use;
    cn->text = Str(cn->text.ptr + use, cn->text.len() - use);
    if (on->next != cn) adopt(em, on->next, cn->prev);
    insert_after(on, em);
    od.next = ci;
    cd.prev = oi;
    od.len -= use;
    cd.len -= use;
    if (!od.len) {
      unlink(on);
      remove(oi);
    }
    if (!cd.len) {
      unlink(cn);
      u32 next = cd.next;
      remove(ci);
      ci = next;
    }
  }
  delims[bottom].next = 0;
  tail = bottom;
}

// "]" at p: a link or image when an inline destination or a known reference follows. Returns the
// offset after it, kNone when the bracket stays text.
u32 Parser::close_bracket(u32 p) {
  if (!brackets.len) return kNone;
  const char* b = cur->buf;
  u32 e = cur->base + cur->len;
  Bracket br = brackets.last();
  auto drop = [&] {
    brackets.pop();
    link_floor = min(link_floor, brackets.len);
    if (brackets.len) brackets.last().inner = true;
  };
  if (!br.image && brackets.len - 1 < link_floor) {
    drop();
    return kNone;
  }
  Str url, title;
  u32 after = kNone;
  if (p + 1 < e && b[p + 1] == '(') after = inline_link(p + 1, &url, &title);
  if (after == kNone) {
    LinkDef* def = nullptr;
    u32 aft = p + 1;
    bool full = false;
    if (p + 1 < e && b[p + 1] == '[') {
      u32 q = p + 1, i = q + 1;
      bool ok = true, nonblank = false;
      while (i < e && b[i] != ']') {
        if (b[i] == '[' || i - q > 999) {
          ok = false;
          break;
        }
        if (b[i] == '\\' && i + 1 < e) i++;
        if (!is_ws((u8)b[i])) nonblank = true;
        i++;
      }
      if (ok && i < e) {
        if (i == q + 1) {
          aft = i + 1;  // collapsed: [text][]
        } else if (nonblank) {
          full = true;
          aft = i + 1;
          def = find_def(Str(b + q + 1, i - q - 1));
        }
      }
    }
    if (!full && !br.inner && p - br.after <= 999) def = find_def(Str(b + br.after, p - br.after));
    if (def) {
      url = def->url;
      title = def->title;
      after = aft;
    }
  }
  if (after == kNone) {
    drop();
    return kNone;
  }
  Node* x = br.node;
  x->kind = br.image ? Kind::Image : Kind::Link;
  x->flags = 0;
  x->text = url;
  x->extra = title;
  x->end = after;
  x->number = p;  // the "]", for unwrap()
  if (x->next) adopt(x, x->next, cur->block->last_child);
  process_emphasis(br.delim);
  brackets.pop();
  link_floor = br.image ? min(link_floor, brackets.len) : brackets.len;
  if (brackets.len) brackets.last().inner = true;
  return after;
}

// "(destination "title")" at b[q] == '('.
//
// A raw destination that fails leaves a memo: up to where it ran (a space, a control character
// or the end) and which of its '(' were still open there. A later attempt that starts after one
// of those, other than the last, runs to the same place with parentheses still open, so it fails
// at once; "[](a[](a[](a..." stays linear.
u32 Parser::inline_link(u32 q, Str* url, Str* title) {
  const char* b = cur->buf;
  u32 e = cur->base + cur->len;
  u32 i = skip_ws(b, q + 1, e);
  if (i < e && b[i] == '<' && i < angle_until) return kNone;
  bool raw = i >= e || b[i] != '<';
  if (raw && q >= dest_lo && q < dest_hi && dest_nopen)
    for (u32 k = 0; k + 1 < dest_nopen; k++)
      if (dest_open[k] == q) return kNone;
  Str dest;
  u32 stop = 0;
  u32 j = scan_dest(b, i, e, &dest, &stop);
  u32 k = j;
  Str t;
  bool ok = j != kNone, has_title = false;
  if (ok) {
    k = skip_ws(b, j, e);
    if (k < e && k > j && (b[k] == '"' || b[k] == '\'' || b[k] == '(')) {
      u32 m = scan_title(b, k, e, &t);
      has_title = true;
      if (m == kNone) ok = false;
      else k = skip_ws(b, m, e);
    }
    ok = ok && k < e && b[k] == ')';
  }
  if (!ok) {
    if (!raw) {
      if (j == kNone) angle_until = stop;
      return kNone;
    }
    u32 x = i, depth = 0;
    for (; x < e; x++) {
      u8 c = (u8)b[x];
      if (c == '\\' && x + 1 < e && is_punct((u8)b[x + 1])) {
        x++;
      } else if (c == '(') {
        if (depth == 32) return kNone;  // the depth cap bounds the work instead
        dest_open[depth++] = x;
      } else if (c == ')') {
        if (depth == 0) return kNone;
        depth--;
      } else if (c <= ' ' || c == 0x7F) {
        break;
      }
    }
    dest_lo = i;
    dest_hi = x;
    dest_nopen = depth;
    return kNone;
  }
  *url = clean(*arena, dest, kDecode);
  *title = has_title ? clean(*arena, t, kDecode) : Str();
  return k + 1;
}

// "<" at p: an autolink or raw HTML. Returns the offset after it, 0 if neither.
u32 Parser::angle(u32 p) {
  const char* b = cur->buf;
  u32 e = cur->base + cur->len;
  u32 i = p + 1;
  if (i < e && is_alpha((u8)b[i])) {
    u32 j = i + 1;
    while (j < e && j - i <= 32 && (is_alnum((u8)b[j]) || b[j] == '+' || b[j] == '.' || b[j] == '-')) j++;
    if (j < e && b[j] == ':' && j - i >= 2 && j - i <= 32) {
      u32 k = j + 1;
      while (k < e && b[k] != '>' && b[k] != '<' && (u8)b[k] > ' ' && b[k] != 0x7F) k++;
      if (k < e && b[k] == '>') {
        Node* l = insert_piece(cur->block->last_child, Kind::Link, i, k);
        l->start = p;
        l->end = k + 1;
        return k + 1;
      }
    }
  }
  u32 j = i;
  while (j < e && (is_alnum((u8)b[j]) || in_set((u8)b[j], ".!#$%&'*+/=?^_`{|}~-"))) j++;
  if (j > i && j < e && b[j] == '@') {
    u32 k = j + 1;
    bool ok = true;
    for (;;) {
      u32 s0 = k;
      while (k < e && (is_alnum((u8)b[k]) || b[k] == '-') && k - s0 < 63) k++;
      if (k == s0 || b[s0] == '-' || b[k - 1] == '-') {
        ok = false;
        break;
      }
      if (k + 1 < e && b[k] == '.' && is_alnum((u8)b[k + 1])) {
        k++;
        continue;
      }
      break;
    }
    if (ok && k < e && b[k] == '>') {
      Node* l = insert_piece(cur->block->last_child, Kind::Link, i, k);
      l->flags |= kEmail;
      l->text = prefixed("mailto:", Str(b + i, k - i));
      l->start = p;
      l->end = k + 1;
      return k + 1;
    }
  }
  u32 q = html_inline(p);
  if (q) {
    Node* h = make(Kind::HtmlInline, p, q);
    h->text = Str(b + p, q - p);
    append_child(cur->block, h);
  }
  return q;
}

// Raw HTML at b[p] == '<'. The searches for a terminator remember where one is known to be
// missing, so a run of unclosed "<!--" stays linear.
u32 Parser::html_inline(u32 p) {
  const char* b = cur->buf;
  u32 e = cur->base + cur->len;
  if (p + 1 >= e) return 0;
  u8 c = (u8)b[p + 1];
  if (is_alpha(c)) return scan_open_tag(b, p, e);
  if (c == '/') return scan_close_tag(b, p, e);
  auto search = [&](u32 from, Str w, u32* missing) -> u32 {
    if (*missing != kNone && from >= *missing) return 0;
    u32 k = find_from(b, from, e, w);
    if (k == kNone) {
      *missing = from;
      return 0;
    }
    return k + (u32)w.len();
  };
  if (c == '?') return search(p + 2, "?>", &no_pi);
  if (c != '!') return 0;
  if (match_at(b, p + 2, e, "--")) {
    if (match_at(b, p + 4, e, ">")) return p + 5;
    if (match_at(b, p + 4, e, "->")) return p + 6;
    return search(p + 4, "-->", &no_comment);
  }
  if (match_at(b, p + 2, e, "[CDATA[")) return search(p + 9, "]]>", &no_cdata);
  if (p + 2 < e && is_alpha((u8)b[p + 2])) return search(p + 3, ">", &no_gt);
  return 0;
}

void Parser::parse_inlines(const Job& job) {
  cur = &job;
  const char* b = job.buf;
  u32 base = job.base, e = job.base + job.len;
  Node* blk = job.block;
  delims.clear();
  delims.push(Delim{});
  tail = 0;
  brackets.clear();
  link_floor = 0;
  angle_until = 0;
  dest_lo = dest_hi = dest_nopen = 0;
  no_comment = no_pi = no_cdata = no_gt = kNone;

  // Backtick runs, so that each code span finds its closer without rescanning.
  runs.clear();
  run_next.clear();
  run_head.clear();
  for (u32 p = base; p < e;) {
    const void* f = memchr(b + p, '`', e - p);
    if (!f) break;
    p = (u32)((const char*)f - b);
    u32 r = 1;
    while (p + r < e && b[p + r] == '`') r++;
    runs.push({p, r});
    p += r;
  }
  if (runs.len) {
    run_next.resize(runs.len);
    for (u32 i = runs.len; i-- > 0;) {
      bool added = false;
      u32& h = run_head.get_or_add(runs[i].len, &added);
      run_next[i] = added ? kNone : h;
      h = i;
    }
  }

  u32 p = base, ts = base;  // ts: start of the text not yet in a node
  while (p < e) {
    u8 c = (u8)b[p];
    if (!kSpecial.on[c]) {
      p++;
      continue;
    }
    switch (c) {
      case '\n': {
        u32 q = p;
        while (q > ts && b[q - 1] == ' ') q--;
        bool hard = p - q >= 2;
        flush(&ts, q);
        append_child(blk, make(hard ? Kind::HardBreak : Kind::SoftBreak, q, p + 1));
        p = skip_sp(b, p + 1, e);
        ts = p;
        break;
      }
      case '\\':
        if (p + 1 < e && b[p + 1] == '\n') {
          flush(&ts, p);
          append_child(blk, make(Kind::HardBreak, p, p + 2));
          p = skip_sp(b, p + 2, e);
          ts = p;
        } else if (p + 1 < e && is_punct((u8)b[p + 1])) {
          flush(&ts, p);
          Node* t = make(Kind::Text, p, p + 2);
          t->text = Str(b + p + 1, 1);
          append_child(blk, t);
          p += 2;
          ts = p;
        } else {
          p++;
        }
        break;
      case '`': {
        u32 r = 1;
        while (p + r < e && b[p + r] == '`') r++;
        u32 q = find_code_closer(p + r, r);
        if (q == kNone) {
          p += r;
          break;
        }
        flush(&ts, p);
        Str code = clean(*arena, Str(b + p + r, q - p - r), kBreakToSpace);
        bool all_spaces = true;
        for (usize i = 0; i < code.len() && all_spaces; i++) all_spaces = code[i] == ' ';
        if (code.len() >= 2 && code[0] == ' ' && code[code.len() - 1] == ' ' && !all_spaces) code = Str(code.ptr + 1, code.len() - 2);
        Node* x = make(Kind::Code, p, q + r);
        x->text = code;
        append_child(blk, x);
        p = q + r;
        ts = p;
        break;
      }
      case '*':
      case '_':
      case '~': {
        u32 r = 1;
        while (p + r < e && b[p + r] == (char)c) r++;
        if (c == '~' && (!opt.gfm || r > 2)) {
          p += r;
          break;
        }
        u32 before = cp_before(b, base, p), after = cp_at(b, p + r, e);
        bool sb = uni_space(before), sa = uni_space(after), pb = uni_punct(before), pa = uni_punct(after);
        bool left = !sa && (!pa || sb || pb);
        bool right = !sb && (!pb || sa || pa);
        bool can_open = left, can_close = right;
        if (c == '_') {
          can_open = left && (!right || pb);
          can_close = right && (!left || pa);
        }
        flush(&ts, p);
        Node* t = add_text(p, p + r);
        if (can_open || can_close) push_delim(t, (char)c, r, can_open, can_close);
        p += r;
        ts = p;
        break;
      }
      case '[':
      case '!': {
        bool image = c == '!';
        if (image && (p + 1 >= e || b[p + 1] != '[')) {
          p++;
          break;
        }
        u32 w = image ? 2 : 1;
        flush(&ts, p);
        Node* t = add_text(p, p + w);
        if (brackets.len) brackets.last().inner = true;
        brackets.push({t, tail, p + w, image, false});
        p += w;
        ts = p;
        break;
      }
      case ']': {
        flush(&ts, p);
        u32 q = close_bracket(p);
        if (q == kNone) {
          p++;
        } else {
          p = q;
          ts = p;
        }
        break;
      }
      case '<': {
        u32 q = 0;
        if (p + 1 < e) {
          flush(&ts, p);
          q = angle(p);
        }
        if (q) {
          p = q;
          ts = p;
        } else {
          p++;
        }
        break;
      }
      case '&': {
        char tmp[8];
        u32 len = 0;
        u32 used = entity_at(b + p, e - p, tmp, &len);
        if (!used) {
          p++;
          break;
        }
        flush(&ts, p);
        char* out = arena_array<char>(*arena, len);
        memcpy(out, tmp, len);
        Node* t = make(Kind::Text, p, p + used);
        t->text = Str(out, len);
        append_child(blk, t);
        p += used;
        ts = p;
        break;
      }
      default: p++; break;
    }
  }
  flush(&ts, e);
  process_emphasis(0);
}

// A node over content [a, z) inserted after `after` (or first in the job block): a verbatim text
// node, or an autolink (url = the text, "mailto:" or "http://" added later by the caller) with the
// text as its child.
Node* Parser::insert_piece(Node* after, Kind k, u32 a, u32 z) {
  const char* b = cur->buf;
  Node* x = make(k, a, z);
  Str text(b + a, z - a);
  if (k == Kind::Link) {
    x->flags = kAutolink;
    x->text = text;
    Node* t = make(Kind::Text, a, z);
    t->flags = kVerbatimBit;
    t->text = text;
    append_child(x, t);
  } else {
    x->flags = kVerbatimBit;
    x->text = text;
  }
  if (after) insert_after(after, x);
  else append_child(cur->block, x);
  return x;
}

// Inline containers nested deeper than max_nesting turn back into their delimiters as text.
Node* Parser::unwrap(Node* x) {
  const char* b = cur->buf;
  u32 open_len, close_at;
  if (x->kind == Kind::Link || x->kind == Kind::Image) {
    open_len = x->kind == Kind::Image ? 2 : 1;
    close_at = x->number;
  } else {
    open_len = x->level;
    close_at = x->end - x->level;
  }
  Node* l = make(Kind::Text, x->start, x->start + open_len);
  l->flags = kVerbatimBit;
  l->text = Str(b + l->start, open_len);
  Node* r = make(Kind::Text, close_at, x->end);
  r->flags = kVerbatimBit;
  r->text = Str(b + close_at, x->end - close_at);
  if (x->first_child) {
    Node* f = x->first_child;
    l->parent = x;
    l->next = f;
    f->prev = l;
    x->first_child = l;
    append_child(x, r);
    splice_children(x);
  } else {
    insert_after(x, l);
    insert_after(l, r);
    unlink(x);
  }
  return l;
}

// Finds autolinks, mentions and ticket references in a verbatim text node, splitting it. Returns
// the last node that replaced it.
Node* Parser::scan_extensions(Node* t) {
  const char* b = cur->buf;
  u32 base = cur->base;
  u32 a = t->start, z = t->end;
  u32 pend = a;
  Node* last = t;
  u32 ext_memo[2] = {0, 0};
  // The decoded code points around the node when text nodes (escapes, entities) touch it: "\_"
  // before "gh-12" is an underscore. kNone when the node starts or ends a word because another
  // kind of node (an emphasis delimiter, a code span) or the content edge is there.
  const Node* tp = t->prev;
  const Node* tn = t->next;
  u32 before = tp && tp->kind == Kind::Text && tp->text.len() ? cp_before(tp->text.ptr, 0, (u32)tp->text.len()) : kNone;
  u32 after = tn && tn->kind == Kind::Text && tn->text.len() ? cp_at(tn->text.ptr, 0, (u32)tn->text.len()) : kNone;
  for (u32 i = a; i < z; i++) {
    u8 c = (u8)b[i];
    u8 prev = i > base ? (u8)b[i - 1] : (u8)'\n';
    // The code point before c for the word boundary rules of mentions and ticket references.
    u32 pcp = kNone;
    if (c == '@' || c == '#' || is_lower(c)) pcp = i == a ? before : prev < 0x80 ? prev : cp_before(b, base, i);
    bool word_start = pcp == kNone || (pcp >= 0x80 && (uni_space(pcp) || uni_punct(pcp)));
    u8 pa = pcp < 0x80 ? (u8)pcp : (u8)'a';  // the ASCII code point before c, else a letter
    bool after_space = i == base || is_ws(prev);
    u32 ms = i, me = 0, prefix_len = 0, number = 0;
    Kind kind = Kind::Text;
    u16 flags = 0;
    bool www = false;
    if (c == '@') {
      if (opt.gfm) {
        u32 k = i;
        while (k > pend && (is_alnum((u8)b[k - 1]) || in_set((u8)b[k - 1], ".+_-"))) k--;
        u32 j = i + 1, dots = 0;
        while (j < z && (is_alnum((u8)b[j]) || in_set((u8)b[j], "-_."))) j++;
        while (j > i + 1 && b[j - 1] == '.') j--;
        for (u32 q = i + 1; q < j; q++) dots += b[q] == '.';
        if (k < i && dots && b[j - 1] != '-' && b[j - 1] != '_') {
          ms = k;
          me = j;
          kind = Kind::Link;
          flags = kEmail;
        }
      }
      if (!me && opt.mentions && (word_start || is_ws(pa) || is_punct(pa)) && i + 1 < z && is_alnum((u8)b[i + 1])) {
        u32 j = i + 2;
        while (j < z && (is_alnum((u8)b[j]) || in_set((u8)b[j], "_.-"))) j++;
        while (b[j - 1] == '.' || b[j - 1] == '-') j--;
        me = j;
        kind = Kind::Mention;
      }
    } else if (c == '#') {
      if (opt.ticket_refs && (word_start || !(is_alnum(pa) || pa == '_' || pa == '&'))) {
        me = ref_number(b, i + 1, z, after, &number);
        if (me) {
          kind = Kind::TicketRef;
          flags = kHashRef;
        }
      }
    } else if (is_lower(c)) {
      if (opt.gfm && (c == 'w' || c == 'h' || c == 'f') && (after_space || in_set(prev, "*_~("))) {
        me = scan_ext_autolink(b, i, z, &www, ext_memo);
        if (me) kind = Kind::Link;
      }
      if (!me && ref_trie.len && (word_start || !(is_alnum(pa) || in_set(pa, "_-.@/\\&#:")))) {
        // The longest listed prefix followed by '-' and a number: with {"team", "team-2"},
        // "team-2-17" is team-2 number 17 and "team-2" is team number 2; "utf-8" stays text. The
        // walk stops where the input leaves the trie, and covers only letters, digits and '-',
        // after which no word starts, so the walks of a text node never overlap.
        u32 node = 0;
        for (u32 k = i; k < z;) {
          u32 ch = ref_trie[node].child;
          doc->prefix_steps++;
          while (ch && ref_trie[ch].byte != (u8)b[k]) {
            ch = ref_trie[ch].sibling;
            doc->prefix_steps++;
          }
          if (!ch) break;
          node = ch;
          k++;
          if (!ref_trie[node].end || k + 1 >= z || b[k] != '-') continue;
          u32 v = 0, end = ref_number(b, k + 1, z, after, &v);
          if (!end) continue;
          me = end;
          number = v;
          prefix_len = k - i;
          kind = Kind::TicketRef;
        }
      }
    }
    if (!me) continue;
    if (ms > pend) last = insert_piece(last, Kind::Text, pend, ms);
    Node* m;
    if (kind == Kind::Link) {
      m = insert_piece(last, Kind::Link, ms, me);
      if (flags & kEmail) {
        m->flags |= kEmail;
        m->text = prefixed("mailto:", m->text);
      } else if (www) {
        m->text = prefixed("http://", m->text);
      }
    } else {
      m = make(kind, ms, me);
      insert_after(last, m);
      if (kind == Kind::Mention) {
        m->text = Str(b + ms + 1, me - ms - 1);
      } else {
        m->text = Str(b + ms, me - ms);
        m->flags = flags;
        m->extra = Str(b + ms, prefix_len);
        m->number = number;
      }
    }
    last = m;
    pend = me;
    i = me - 1;
  }
  if (last == t) return t;
  if (pend < z) last = insert_piece(last, Kind::Text, pend, z);
  unlink(t);
  return last;
}

// Joins adjacent text nodes of a child list (scanning verbatim ones for the extensions first).
void Parser::merge_children(Node* parent, bool extensions) {
  for (Node* t = parent->first_child; t; t = t->next) {
    if (t->kind != Kind::Text || !(t->flags & kVerbatimBit)) continue;
    while (t->next && t->next->kind == Kind::Text && (t->next->flags & kVerbatimBit) && t->next->start == t->end) {
      Node* x = t->next;
      t->end = x->end;
      t->text = Str(t->text.ptr, t->text.len() + x->text.len());
      unlink(x);
    }
    if (extensions) t = scan_extensions(t);
  }
  for (Node* t = parent->first_child; t; t = t->next) {
    if (t->kind != Kind::Text) continue;
    Node* last = t;
    usize total = t->text.len();
    while (last->next && last->next->kind == Kind::Text && last->next->start == last->end) {
      last = last->next;
      total += last->text.len();
    }
    if (last == t) continue;
    char* out = arena_array<char>(*arena, total);
    usize o = 0;
    for (Node* x = t;; x = x->next) {
      memcpy(out + o, x->text.ptr, x->text.len());
      o += x->text.len();
      if (x == last) break;
    }
    t->end = last->end;
    for (bool done = false; !done;) {
      Node* x = t->next;
      done = x == last;
      unlink(x);
    }
    t->text = Str(out, total);
    t->flags &= (u16)~kVerbatimBit;
  }
}

namespace {

// A payload in a job's copied content moves into the input when the bytes are there unchanged.
Str remap(const Job& j, const char* src, Str t) {
  if (j.buf == src || !t.len()) return t;
  uintptr_t lo = (uintptr_t)(j.buf + j.base), hi = (uintptr_t)(j.buf + j.base + j.len), p = (uintptr_t)t.ptr;
  if (p < lo || p + t.len() > hi) return t;
  u32 off = (u32)(t.ptr - j.buf);
  u32 i = seg_index(j, off);
  u32 seg_end = i + 1 < j.nsegs ? j.segs[i + 1].buf : j.base + j.len;
  if (off + t.len() > seg_end) return t;
  const char* m = src + j.segs[i].src + (off - j.segs[i].buf);
  return memcmp(m, t.ptr, t.len()) == 0 ? Str(m, t.len()) : t;
}

}  // namespace

void Parser::finish_inlines(const Job& job) {
  cur = &job;
  Node* blk = job.block;

  // Nesting cap.
  u32 depth = 0;
  for (Node* x = blk->first_child; x;) {
    if (is_inline_container(x->kind) && !x->has(kAutolink)) {
      if (depth >= opt.max_nesting) {
        x = unwrap(x);
        continue;
      }
      if (x->first_child) {
        depth++;
        x = x->first_child;
        continue;
      }
    }
    while (x && !x->next) {
      x = x->parent;
      if (x == blk) x = nullptr;
      else depth--;
    }
    if (x) x = x->next;
  }

  // Merge text, find the extensions outside links.
  u32 in_link = 0;
  for (Node* x = blk;;) {
    if (x->first_child) {
      if (x != blk && (x->kind == Kind::Link || x->kind == Kind::Image)) in_link++;
      merge_children(x, in_link == 0);
      x = x->first_child;
      continue;
    }
    while (x != blk && !x->next) {
      x = x->parent;
      if (x != blk && (x->kind == Kind::Link || x->kind == Kind::Image)) in_link--;
    }
    if (x == blk) break;
    x = x->next;
  }

  // Content offsets to input offsets; drop the scratch values.
  for (Node* x = blk->first_child; x;) {
    u32 a = x->start, z = x->end;
    x->start = map_pos(job, a);
    x->end = z > a ? map_pos(job, z - 1) + 1 : x->start;
    // A line break ends after the whole "\r\n".
    if ((x->kind == Kind::SoftBreak || x->kind == Kind::HardBreak) && x->end < n && s[x->end - 1] == '\r' && s[x->end] == '\n')
      x->end++;
    x->text = remap(job, s, x->text);
    x->extra = remap(job, s, x->extra);
    x->flags &= (u16)~kVerbatimBit;
    if (x->kind == Kind::Link || x->kind == Kind::Image) x->number = 0;
    if (x->kind == Kind::Emph || x->kind == Kind::Strong || x->kind == Kind::Strikethrough) x->level = 0;
    if (x->first_child) {
      x = x->first_child;
      continue;
    }
    while (x && !x->next) {
      x = x->parent;
      if (x == blk) x = nullptr;
    }
    if (x) x = x->next;
  }
}

// ------------------------------------------------------------------------------------------
// Public API

bool Walk::next() {
  if (!node) {
    if (entering || !root) return false;
    node = root;
    entering = true;
    return true;
  }
  if (entering) {
    if (node->first_child) node = node->first_child;
    else entering = false;
    return true;
  }
  if (node == root) {
    node = nullptr;
    entering = true;
    return false;
  }
  if (node->next) {
    node = node->next;
    entering = true;
  } else {
    node = node->parent;
  }
  return true;
}

const char* kind_name(Kind k) {
  switch (k) {
    case Kind::Document: return "document";
    case Kind::BlockQuote: return "block_quote";
    case Kind::List: return "list";
    case Kind::Item: return "item";
    case Kind::Paragraph: return "paragraph";
    case Kind::Heading: return "heading";
    case Kind::ThematicBreak: return "thematic_break";
    case Kind::CodeBlock: return "code_block";
    case Kind::HtmlBlock: return "html_block";
    case Kind::Table: return "table";
    case Kind::TableRow: return "table_row";
    case Kind::TableCell: return "table_cell";
    case Kind::Text: return "text";
    case Kind::SoftBreak: return "soft_break";
    case Kind::HardBreak: return "hard_break";
    case Kind::Code: return "code";
    case Kind::Emph: return "emph";
    case Kind::Strong: return "strong";
    case Kind::Strikethrough: return "strikethrough";
    case Kind::Link: return "link";
    case Kind::Image: return "image";
    case Kind::HtmlInline: return "html_inline";
    case Kind::Mention: return "mention";
    case Kind::TicketRef: return "ticket_ref";
  }
  return "?";
}

Str code_language(const Node* x) {
  Str info = x->extra;
  usize i = 0;
  while (i < info.len() && !is_ws((u8)info[i])) i++;
  return Str(info.ptr, i);
}

namespace {

void dump_str(String* out, Str t) {
  out->append('"');
  for (usize i = 0; i < t.len(); i++) {
    u8 c = (u8)t[i];
    if (c == '"' || c == '\\') {
      out->append('\\');
      out->append((char)c);
    } else if (c == '\n') {
      out->append("\\n");
    } else if (c == '\t') {
      out->append("\\t");
    } else if (c < 0x20 || c == 0x7F) {
      out->appendf("\\x%02x", c);
    } else {
      out->append((char)c);
    }
  }
  out->append('"');
}

}  // namespace

void dump(const Doc* doc, String* out, const DumpOptions& options) {
  u32 depth = 0;
  for (Walk w{doc->root}; w.next();) {
    const Node* x = w.node;
    if (!w.entering) {
      out->append(')');
      depth--;
      continue;
    }
    if (x != doc->root) out->append('\n');
    for (u32 i = 0; i < depth; i++) out->append("  ");
    depth++;
    out->append('(');
    out->append(cstr(kind_name(x->kind)));
    switch (x->kind) {
      case Kind::Heading: out->appendf(" %u", (unsigned)x->level); break;
      case Kind::List:
        if (x->has(kOrdered)) out->appendf(" %u%c", (unsigned)x->number, (char)x->level);
        else out->appendf(" %c", (char)x->level);
        out->append(x->has(kTight) ? Str(" tight") : Str(" loose"));
        break;
      case Kind::Item:
        if (x->has(kTask)) out->append(x->has(kChecked) ? Str(" [x]") : Str(" [ ]"));
        break;
      case Kind::CodeBlock:
        if (x->extra.len()) {
          out->append(" info=");
          dump_str(out, x->extra);
        }
        out->append(' ');
        dump_str(out, x->text);
        break;
      case Kind::Link:
      case Kind::Image:
        out->append(' ');
        dump_str(out, x->text);
        if (x->extra.len()) {
          out->append(" title=");
          dump_str(out, x->extra);
        }
        if (x->has(kAutolink)) out->append(" autolink");
        break;
      case Kind::TableRow:
        if (x->has(kHeader)) out->append(" header");
        break;
      case Kind::TableCell: {
        constexpr Str names[] = {"", " left", " center", " right"};
        out->append(names[x->level & 3]);
        break;
      }
      case Kind::HtmlBlock:
      case Kind::Text:
      case Kind::Code:
      case Kind::HtmlInline:
      case Kind::Mention:
      case Kind::TicketRef:
        out->append(' ');
        dump_str(out, x->text);
        break;
      default: break;
    }
    if (options.ranges) out->appendf(" @%u-%u", x->start, x->end);
  }
}

namespace {

// Where the HTML goes: a String, or nowhere while to_html measures it.
struct HtmlSink {
  String* out = nullptr;  // null while measuring
  u64 len = 0;            // bytes written or measured
  u64 limit = ~0ull;      // measuring: the most bytes to count; past it, over is set
  bool over = false;
  bool any = false;       // something precedes the next byte
  u64 work = 0;           // bytes measured or written
  char last = 0;          // the byte before the next one

  // Whether n more bytes fit (always, when writing); sets over when they do not.
  bool fits(u64 n) {
    if (out) return true;
    if (!over && n <= limit - len) return true;
    over = true;
    return false;
  }
  void put(Str s) {
    if (!s.len() || !fits(s.len())) return;
    if (out) out->append(s);
    len += s.len();
    work += s.len();
    any = true;
    last = s.ptr[s.len() - 1];
  }
  void put(char c) { put(Str(&c, 1)); }
  void put_u32(u32 v) {
    char d[10];
    u32 i = sizeof d;
    do d[--i] = (char)('0' + v % 10);
    while (v /= 10);
    put(Str(d + i, sizeof d - i));
  }
};

// The escapes are at least as long as their input, so input that cannot fit is not scanned.
void html_escape(HtmlSink& out, Str t) {
  if (!out.fits(t.len())) return;
  usize from = 0;
  for (usize i = 0; i < t.len(); i++) {
    Str rep;
    switch (t[i]) {
      case '&': rep = "&amp;"; break;
      case '<': rep = "&lt;"; break;
      case '>': rep = "&gt;"; break;
      case '"': rep = "&quot;"; break;
      default: continue;
    }
    out.put(Str(t.ptr + from, i - from));
    out.put(rep);
    from = i + 1;
  }
  out.put(Str(t.ptr + from, t.len() - from));
}

void url_escape(HtmlSink& out, Str t) {
  if (!out.fits(t.len())) return;
  for (usize i = 0; i < t.len(); i++) {
    u8 c = (u8)t[i];
    if (c == '&') out.put("&amp;");
    else if (c == '\'') out.put("&#x27;");
    else if (is_alnum(c) || in_set(c, "-_.+!*(),%#@?=;:/$~")) out.put((char)c);
    else {
      out.put('%');
      out.put("0123456789ABCDEF"[c >> 4]);
      out.put("0123456789ABCDEF"[c & 15]);
    }
  }
}

void cr(HtmlSink& out) {
  if (out.any && out.last != '\n') out.put('\n');
}

// Whether t[i] == '<' opens or closes one of the tags GFM disallows in raw HTML (any case), followed
// by whitespace, '>', '/' or the end of t.
bool disallowed_tag(Str t, usize i) {
  constexpr Str names[] = {"title", "textarea", "style", "xmp", "iframe", "noembed", "noframes", "script", "plaintext"};
  usize p = i + 1;
  if (p < t.len() && t[p] == '/') p++;
  for (Str name : names) {
    if (t.len() - p < name.len()) continue;
    usize k = 0;
    while (k < name.len() && to_lower((u8)t[p + k]) == (u8)name[k]) k++;
    if (k < name.len()) continue;
    usize q = p + k;
    if (q == t.len() || is_sp((u8)t[q]) || t[q] == '\n' || t[q] == '\r' || t[q] == '\f' || t[q] == '>' || t[q] == '/') return true;
  }
  return false;
}

// Raw HTML; with filter (GFM documents) the '<' of a disallowed tag becomes "&lt;", so "<script>"
// renders as text. The output is at least as long as t, so t that cannot fit is not scanned.
void put_raw_html(HtmlSink& out, Str t, bool filter) {
  if (!filter) {
    out.put(t);
    return;
  }
  if (!out.fits(t.len())) return;
  usize from = 0;
  for (usize i = 0; i < t.len(); i++) {
    if (t[i] != '<' || !disallowed_tag(t, i)) continue;
    out.put(Str(t.ptr + from, i - from));
    out.put("&lt;");
    from = i + 1;
  }
  out.put(Str(t.ptr + from, t.len() - from));
}

bool tight_paragraph(const Node* x) {
  const Node* item = x->parent;
  return item && item->kind == Kind::Item && item->parent && item->parent->has(kTight);
}

constexpr Str kHtmlPadCells[] = {"<td>", "<td align=\"left\">", "<td align=\"center\">", "<td align=\"right\">"};

// The bytes of an empty cell padding a short row under header cell h (null past the header).
u64 pad_cell_len(const Node* h) {
  return kHtmlPadCells[h ? h->level & 3 : 0].len() + Str("</td>\n").len();
}

// Renders doc, stopping once a measure passes out.limit. Measuring, a short row's padding is the
// padding of an empty row (pad, summed over the header once per table) less its present cells,
// so the measure is linear in the tree however wide the tables are, and allocates nothing.
void render_html(const Doc* doc, HtmlSink& out) {
  const Node* plain = nullptr;  // the image whose description renders as alt text
  u64 pad = 0;                  // measuring: the padding of an empty row of the current table
  for (Walk w{doc->root}; !out.over && w.next();) {
    const Node* x = w.node;
    bool in = w.entering;
    if (plain) {
      if (x == plain && !in) {
        plain = nullptr;
        out.put('"');
        if (x->extra.len()) {
          out.put(" title=\"");
          html_escape(out, x->extra);
          out.put('"');
        }
        out.put(" />");
        continue;
      }
      if (!in) continue;
      switch (x->kind) {
        case Kind::Text:
        case Kind::Code:
        case Kind::HtmlInline:
        case Kind::TicketRef: html_escape(out, x->text); break;
        case Kind::Mention:
          out.put('@');
          html_escape(out, x->text);
          break;
        case Kind::SoftBreak:
        case Kind::HardBreak: out.put(' '); break;
        default: break;
      }
      continue;
    }
    switch (x->kind) {
      case Kind::Document: break;
      case Kind::BlockQuote:
        cr(out);
        out.put(in ? Str("<blockquote>\n") : Str("</blockquote>\n"));
        break;
      case Kind::List:
        cr(out);
        if (!in) {
          out.put(x->has(kOrdered) ? Str("</ol>\n") : Str("</ul>\n"));
        } else if (!x->has(kOrdered)) {
          out.put("<ul>\n");
        } else if (x->number != 1) {
          out.put("<ol start=\"");
          out.put_u32(x->number);
          out.put("\">\n");
        } else {
          out.put("<ol>\n");
        }
        break;
      case Kind::Item:
        if (in) {
          cr(out);
          out.put("<li>");
          if (x->has(kTask))
            out.put(x->has(kChecked) ? Str("<input checked=\"\" disabled=\"\" type=\"checkbox\"> ")
                                     : Str("<input disabled=\"\" type=\"checkbox\"> "));
        } else {
          out.put("</li>\n");
        }
        break;
      case Kind::Paragraph:
        if (tight_paragraph(x)) break;
        if (in) {
          cr(out);
          out.put("<p>");
        } else {
          out.put("</p>\n");
        }
        break;
      case Kind::Heading:
        if (in) cr(out);
        out.put(in ? Str("<h") : Str("</h"));
        out.put_u32(x->level);
        out.put(in ? Str(">") : Str(">\n"));
        break;
      case Kind::ThematicBreak:
        if (!in) break;
        cr(out);
        out.put("<hr />\n");
        break;
      case Kind::CodeBlock: {
        if (!in) break;
        cr(out);
        out.put("<pre><code");
        Str lang = code_language(x);
        if (lang.len()) {
          out.put(" class=\"language-");
          html_escape(out, lang);
          out.put('"');
        }
        out.put('>');
        html_escape(out, x->text);
        if (x->number) out.put('\n');
        out.put("</code></pre>\n");
        break;
      }
      case Kind::HtmlBlock:
        if (!in) break;
        cr(out);
        put_raw_html(out, x->text, doc->gfm);
        out.put('\n');
        break;
      case Kind::Table:
        if (in) {
          cr(out);
          out.put("<table>\n");
          if (!out.out) {
            pad = 0;
            const Node* h = x->first_child ? x->first_child->first_child : nullptr;
            for (u32 c = 0; c < x->number; c++, h = h ? h->next : nullptr) pad += pad_cell_len(h);
          }
        } else {
          if (x->first_child && x->first_child->next) out.put("</tbody>\n");
          out.put("</table>\n");
        }
        break;
      case Kind::TableRow:
        if (in) {
          if (x->prev && !x->prev->prev) out.put("<tbody>\n");
          if (x->has(kHeader)) out.put("<thead>\n");
          out.put("<tr>\n");
        } else {
          // Short rows hold only their cells; the missing ones render empty, aligned as the header's.
          u32 n = 0, cols = x->parent ? x->parent->number : 0;
          for (const Node* c = x->first_child; c; c = c->next) n++;
          const Node* h = x->parent && x->parent->first_child ? x->parent->first_child->first_child : nullptr;
          if (!out.out) {
            if (n < cols) {
              u64 rest = pad;
              for (u32 c = 0; c < n; c++, h = h ? h->next : nullptr) rest -= pad_cell_len(h);
              if (out.fits(rest)) {
                out.len += rest;
                out.work += rest;
              }
            }
          } else {
            for (u32 c = 0; c < n && h; c++) h = h->next;
            for (u32 c = n; c < cols; c++, h = h ? h->next : nullptr) {
              out.put(kHtmlPadCells[h ? h->level & 3 : 0]);
              out.put("</td>\n");
            }
          }
          out.put("</tr>\n");
          if (x->has(kHeader)) out.put("</thead>\n");
        }
        break;
      case Kind::TableCell: {
        bool head = x->parent && x->parent->has(kHeader);
        if (in) {
          constexpr Str aligns[] = {"", " align=\"left\"", " align=\"center\"", " align=\"right\""};
          out.put(head ? Str("<th") : Str("<td"));
          out.put(aligns[x->level & 3]);
          out.put('>');
        } else {
          out.put(head ? Str("</th>\n") : Str("</td>\n"));
        }
        break;
      }
      case Kind::Text:
        if (in) html_escape(out, x->text);
        break;
      case Kind::SoftBreak:
        if (in) out.put('\n');
        break;
      case Kind::HardBreak:
        if (in) out.put("<br />\n");
        break;
      case Kind::Code:
        if (!in) break;
        out.put("<code>");
        html_escape(out, x->text);
        out.put("</code>");
        break;
      case Kind::Emph: out.put(in ? Str("<em>") : Str("</em>")); break;
      case Kind::Strong: out.put(in ? Str("<strong>") : Str("</strong>")); break;
      case Kind::Strikethrough: out.put(in ? Str("<del>") : Str("</del>")); break;
      case Kind::Link:
        if (!in) {
          out.put("</a>");
          break;
        }
        out.put("<a href=\"");
        url_escape(out, x->text);
        out.put('"');
        if (x->extra.len()) {
          out.put(" title=\"");
          html_escape(out, x->extra);
          out.put('"');
        }
        out.put('>');
        break;
      case Kind::Image:
        if (!in) break;
        out.put("<img src=\"");
        url_escape(out, x->text);
        out.put("\" alt=\"");
        plain = x;
        break;
      case Kind::HtmlInline:
        if (in) put_raw_html(out, x->text, doc->gfm);
        break;
      case Kind::Mention:
        if (!in) break;
        out.put("<span class=\"mention\">@");
        html_escape(out, x->text);
        out.put("</span>");
        break;
      case Kind::TicketRef:
        if (!in) break;
        out.put("<span class=\"ticket\">");
        html_escape(out, x->text);
        out.put("</span>");
        break;
    }
  }
}

}  // namespace

bool to_html(const Doc* doc, String* out, const HtmlOptions& options) {
  usize old = out->len();
  char last = old ? out->str()[old - 1] : 0;
  HtmlSink m;
  // A String holds at most 0xFFFFFFFE bytes before its terminating 0.
  m.limit = min<u64>(options.max_bytes, 0xFFFFFFFEull - old);
  m.any = old > 0;
  m.last = last;
  render_html(doc, m);
  if (options.work) *options.work += m.work;
  if (m.over) return false;
  if (!m.len) return true;
  out->buf.reserve((u32)(old + m.len + 1));
  HtmlSink w;
  w.out = out;
  w.any = old > 0;
  w.last = last;
  render_html(doc, w);
  if (options.work) *options.work += w.work;
  IW_ASSERT(w.len == m.len);
  return true;
}

Doc* parse(Str src, Arena& arena, const Options& options) {
  Parser p;
  p.s = src.ptr ? src.ptr : "";
  p.n = (u32)min<usize>(src.len(), 0xFFFFFFFEu);
  p.arena = &arena;
  p.opt = options;
  p.doc = arena_new<Doc>(arena);
  p.doc->src = Str(p.s, p.n);
  p.doc->gfm = p.opt.gfm;
  if (p.opt.ticket_refs) p.index_ref_prefixes();
  p.run();
  for (u32 i = 0; i < p.jobs.len; i++) {
    p.parse_inlines(p.jobs[i]);
    p.finish_inlines(p.jobs[i]);
  }
  p.doc->nodes = 0;
  for (Walk w{p.doc->root}; w.next();) {
    if (!w.entering) continue;
    const_cast<Node*>(w.node)->flags &= (u16)~kBlankBit;
    p.doc->nodes++;
  }
  return p.doc;
}

}  // namespace iw::md
