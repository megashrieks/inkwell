// Backtracking regular expressions for input rules (see regex.h).
#include "model/regex.h"

namespace iw::model {

bool js_space(u32 c) {
  return (c >= 9 && c <= 13) || c == ' ' || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 ||
         c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000 || c == 0xFEFF;
}

Str js_trim_start(Str s) {
  usize i = 0;
  while (i < s.len()) {
    u32 cp;
    u32 n = utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (!js_space(cp)) break;
    i += n;
  }
  return sub(s, i);
}

Str js_trim_end(Str s) {
  usize end = s.len();
  while (end > 0) {
    usize start = end - 1;
    while (start > 0 && ((u8)s[start] & 0xC0) == 0x80 && end - start < 4) start--;
    u32 cp;
    if (utf8_decode(s.ptr + start, end - start, &cp) != end - start || !js_space(cp)) break;
    end = start;
  }
  return sub(s, 0, end);
}

namespace {

enum Builtin : u8 { BNone, BDigit, BWord, BSpace };

struct ClassItem {
  u32 lo, hi;
  Builtin builtin;
  bool neg;  // builtin negated (\D \W \S inside a class)
};

struct CharClass {
  Array<ClassItem> items;
  bool negate = false;
};

bool is_js_space(u32 c) { return js_space(c); }
bool is_js_word(u32 c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
bool builtin_has(Builtin b, u32 c) {
  switch (b) {
    case BDigit: return c >= '0' && c <= '9';
    case BWord: return is_js_word(c);
    case BSpace: return is_js_space(c);
    default: return false;
  }
}
u32 fold(u32 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

bool class_has(const CharClass& cls, u32 c, bool icase) {
  bool in = false;
  for (const ClassItem& it : cls.items) {
    if (it.builtin) {
      if (builtin_has(it.builtin, c) != it.neg) in = true;
    } else if (c >= it.lo && c <= it.hi) {
      in = true;
    } else if (icase) {
      u32 f = fold(c), u = (c >= 'a' && c <= 'z') ? c - 32 : c;
      if ((f >= it.lo && f <= it.hi) || (u >= it.lo && u <= it.hi)) in = true;
    }
    if (in) break;
  }
  return in != cls.negate;
}

struct RNode {
  enum Kind : u8 { Empty, Char, Any, Class, Cat, Alt, Group, Repeat, Bol, Eol, Look, WordB } kind = Empty;
  u32 cp = 0;
  u32 cls = 0;
  i32 group = -1;  // Group: capture index (-1 non-capturing)
  i32 min = 0, max = 0;
  bool lazy = false, behind = false, negate = false;
  Array<RNode*> kids;
};

enum Op : u8 { OChar, OAny, OClass, OSplit, OJmp, OSave, OMatch, OBol, OEol, OLook, OWordB };

struct Inst {
  Op op;
  bool neg = false;
  bool behind = false;
  u32 x = 0, y = 0;
  i32 min_w = 0, max_w = 0;  // lookbehind width in code points
};

}  // namespace

struct Regex {
  Array<Inst> prog;
  Array<CharClass> classes;
  u32 groups = 1;
  bool icase = false;
  bool anchored = false;  // every match starts at 0
  i32 first = -1;         // pc of the first consuming instruction when it must match the first char
  i32 last = -1;          // pc of the matcher that must match the last char (pattern ends with it then $)
};

namespace {

struct Parser {
  Str s;
  usize i = 0;
  Regex* re;
  Array<RNode*> all;
  const char* error = nullptr;
  u32 next_group = 1;

  RNode* make(RNode::Kind k) {
    RNode* n = heap_new<RNode>();
    n->kind = k;
    all.push(n);
    return n;
  }
  bool at_end() const { return i >= s.len(); }
  char peek(usize k = 0) const { return i + k < s.len() ? s[i + k] : 0; }
  RNode* fail(const char* msg) {
    if (!error) error = msg;
    return nullptr;
  }
  u32 next_cp() {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    return cp;
  }

  static i32 hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  }
  bool read_hex(usize n, u32* out) {
    u32 v = 0;
    for (usize k = 0; k < n; k++) {
      i32 h = hexval(peek(k));
      if (h < 0) return false;
      v = v * 16 + (u32)h;
    }
    i += n;
    *out = v;
    return true;
  }

  // After '\'. Returns the code point, or 0 with *builtin set for class escapes. Outside classes,
  // \b and \B set *boundary instead.
  bool escape(u32* cp, Builtin* builtin, bool* neg, bool in_class, i32* boundary = nullptr) {
    *builtin = BNone;
    *neg = false;
    if (at_end()) {
      fail("trailing backslash");
      return false;
    }
    char c = s[i++];
    switch (c) {
      case 'd': *builtin = BDigit; return true;
      case 'D': *builtin = BDigit, *neg = true; return true;
      case 'w': *builtin = BWord; return true;
      case 'W': *builtin = BWord, *neg = true; return true;
      case 's': *builtin = BSpace; return true;
      case 'S': *builtin = BSpace, *neg = true; return true;
      case 't': *cp = '\t'; return true;
      case 'n': *cp = '\n'; return true;
      case 'r': *cp = '\r'; return true;
      case 'f': *cp = '\f'; return true;
      case 'v': *cp = '\v'; return true;
      case '0': *cp = 0; return true;
      case 'b':
      case 'B':
        if (in_class) {
          *cp = c == 'b' ? '\b' : 'B';
          return true;
        }
        *boundary = c == 'b' ? 1 : 2;
        return true;
      case 'x':
        if (read_hex(2, cp)) return true;
        *cp = 'x';
        return true;
      case 'u':
        if (peek() == '{') {
          usize save = i;
          i++;
          u32 v = 0;
          usize digits = 0;
          while (!at_end() && hexval(peek()) >= 0 && digits < 6) {
            v = v * 16 + (u32)hexval(s[i++]);
            digits++;
          }
          if (digits && peek() == '}') {
            i++;
            *cp = v;
            return true;
          }
          i = save;
        }
        if (read_hex(4, cp)) {
          // A surrogate pair written as two escapes.
          if (*cp >= 0xD800 && *cp <= 0xDBFF && peek() == '\\' && peek(1) == 'u') {
            usize save = i;
            i += 2;
            u32 lo;
            if (read_hex(4, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
              *cp = 0x10000 + ((*cp - 0xD800) << 10) + (lo - 0xDC00);
              return true;
            }
            i = save;
          }
          return true;
        }
        *cp = 'u';
        return true;
      case 'p':
      case 'P': fail("unicode property escapes are not supported"); return false;
      default:
        if (c >= '1' && c <= '9') {
          fail("back references are not supported");
          return false;
        }
        i--;
        *cp = next_cp();
        return true;
    }
  }

  RNode* parse_class() {
    u32 idx = re->classes.len;
    CharClass& cls = re->classes.emplace();
    if (peek() == '^') {
      cls.negate = true;
      i++;
    }
    bool first = true;
    for (;;) {
      if (at_end()) return fail("unterminated character class");
      if (peek() == ']') break;  // [] and [^] are valid (empty and full) classes in JavaScript
      first = false;
      u32 lo;
      Builtin b;
      bool neg;
      if (peek() == '\\') {
        i++;
        if (!escape(&lo, &b, &neg, true)) return nullptr;
        if (b) {
          re->classes[idx].items.push({0, 0, b, neg});
          continue;
        }
      } else {
        lo = next_cp();
      }
      u32 hi = lo;
      if (peek() == '-' && peek(1) != ']' && i + 1 < s.len()) {
        i++;
        if (peek() == '\\') {
          i++;
          if (!escape(&hi, &b, &neg, true)) return nullptr;
          if (b) return fail("invalid class range");
        } else {
          hi = next_cp();
        }
        if (hi < lo) return fail("class range out of order");
      }
      re->classes[idx].items.push({lo, hi, BNone, false});
    }
    (void)first;
    i++;  // ]
    RNode* n = make(RNode::Class);
    n->cls = idx;
    return n;
  }

  RNode* parse_atom() {
    char c = peek();
    if (c == '(') {
      i++;
      RNode* g = nullptr;
      if (peek() == '?') {
        if (peek(1) == ':') {
          i += 2;
          g = make(RNode::Group);
        } else if (peek(1) == '=' || peek(1) == '!') {
          g = make(RNode::Look);
          g->negate = peek(1) == '!';
          i += 2;
        } else if (peek(1) == '<' && (peek(2) == '=' || peek(2) == '!')) {
          g = make(RNode::Look);
          g->behind = true;
          g->negate = peek(2) == '!';
          i += 3;
        } else {
          return fail("unsupported group syntax");
        }
      } else {
        g = make(RNode::Group);
        if (next_group >= kRegexMaxGroups) return fail("too many groups");
        g->group = (i32)next_group++;
      }
      RNode* inner = parse_alt();
      if (!inner) return nullptr;
      if (peek() != ')') return fail("missing )");
      i++;
      g->kids.push(inner);
      return g;
    }
    if (c == '[') {
      i++;
      return parse_class();
    }
    if (c == '.') {
      i++;
      return make(RNode::Any);
    }
    if (c == '^') {
      i++;
      return make(RNode::Bol);
    }
    if (c == '$') {
      i++;
      return make(RNode::Eol);
    }
    if (c == '\\') {
      i++;
      u32 cp;
      Builtin b;
      bool neg;
      i32 boundary = 0;
      if (!escape(&cp, &b, &neg, false, &boundary)) return nullptr;
      if (boundary) {
        RNode* n = make(RNode::WordB);
        n->negate = boundary == 2;
        return n;
      }
      if (b) {
        u32 idx = re->classes.len;
        re->classes.emplace().items.push({0, 0, b, neg});
        RNode* n = make(RNode::Class);
        n->cls = idx;
        return n;
      }
      RNode* n = make(RNode::Char);
      n->cp = cp;
      return n;
    }
    if (c == '*' || c == '+' || c == '?') return fail("nothing to repeat");
    if (c == ')') return fail("unmatched )");
    RNode* n = make(RNode::Char);
    n->cp = next_cp();
    return n;
  }

  // {n}, {n,}, {n,m} at i (after '{'). False when the text is not a quantifier.
  bool parse_braces(i32* min, i32* max) {
    usize save = i;
    auto num = [&](i32* out) {
      usize start = i;
      i32 v = 0;
      while (!at_end() && peek() >= '0' && peek() <= '9') {
        v = v * 10 + (peek() - '0');
        if (v > 1000) v = 1000;
        i++;
      }
      *out = v;
      return i > start;
    };
    if (!num(min)) {
      i = save;
      return false;
    }
    *max = *min;
    if (peek() == ',') {
      i++;
      if (peek() == '}') *max = -1;
      else if (!num(max)) {
        i = save;
        return false;
      }
    }
    if (peek() != '}') {
      i = save;
      return false;
    }
    i++;
    return true;
  }

  RNode* parse_repeat() {
    RNode* atom = parse_atom();
    if (!atom) return nullptr;
    for (;;) {
      char c = peek();
      i32 min, max;
      if (c == '*') min = 0, max = -1, i++;
      else if (c == '+') min = 1, max = -1, i++;
      else if (c == '?') min = 0, max = 1, i++;
      else if (c == '{') {
        i++;
        if (!parse_braces(&min, &max)) {
          i--;
          return atom;  // a literal '{' follows
        }
        if (max >= 0 && max < min) return fail("numbers out of order in quantifier");
      } else {
        return atom;
      }
      if (atom->kind == RNode::Bol || atom->kind == RNode::Eol || atom->kind == RNode::WordB || (atom->kind == RNode::Look && atom->behind))
        return fail("nothing to repeat");
      RNode* r = make(RNode::Repeat);
      r->min = min;
      r->max = max;
      if (peek() == '?') {
        r->lazy = true;
        i++;
      }
      r->kids.push(atom);
      atom = r;
    }
  }

  RNode* parse_cat() {
    RNode* cat = make(RNode::Cat);
    while (!at_end() && peek() != '|' && peek() != ')') {
      RNode* r = parse_repeat();
      if (!r) return nullptr;
      cat->kids.push(r);
    }
    return cat;
  }

  RNode* parse_alt() {
    RNode* first = parse_cat();
    if (!first) return nullptr;
    if (peek() != '|') return first;
    RNode* alt = make(RNode::Alt);
    alt->kids.push(first);
    while (peek() == '|') {
      i++;
      RNode* next = parse_cat();
      if (!next) return nullptr;
      alt->kids.push(next);
    }
    return alt;
  }
};

// Width bounds in code points (max -1: unbounded).
void width(const RNode* n, i32* mn, i32* mx) {
  switch (n->kind) {
    case RNode::Char:
    case RNode::Any:
    case RNode::Class: *mn = *mx = 1; return;
    case RNode::Cat: {
      i32 a = 0, b = 0;
      for (const RNode* k : n->kids) {
        i32 x, y;
        width(k, &x, &y);
        a += x;
        b = b < 0 || y < 0 ? -1 : b + y;
      }
      *mn = a, *mx = b;
      return;
    }
    case RNode::Alt: {
      i32 a = 0x7FFFFFFF, b = 0;
      for (const RNode* k : n->kids) {
        i32 x, y;
        width(k, &x, &y);
        a = min(a, x);
        b = b < 0 || y < 0 ? -1 : max(b, y);
      }
      *mn = a, *mx = b;
      return;
    }
    case RNode::Group: width(n->kids[0], mn, mx); return;
    case RNode::Repeat: {
      i32 x, y;
      width(n->kids[0], &x, &y);
      *mn = x * n->min;
      *mx = n->max < 0 || y < 0 ? (y == 0 ? 0 : -1) : y * n->max;
      return;
    }
    default: *mn = *mx = 0; return;
  }
}

struct Emitter {
  Regex* re;
  const char* error = nullptr;

  u32 emit(Inst in) {
    re->prog.push(in);
    return re->prog.len - 1;
  }

  void node(const RNode* n) {
    switch (n->kind) {
      case RNode::Empty: return;
      case RNode::Char: emit({.op = OChar, .x = n->cp}); return;
      case RNode::Any: emit({.op = OAny}); return;
      case RNode::Class: emit({.op = OClass, .x = n->cls}); return;
      case RNode::Bol: emit({.op = OBol}); return;
      case RNode::Eol: emit({.op = OEol}); return;
      case RNode::WordB: emit({.op = OWordB, .neg = n->negate}); return;
      case RNode::Cat:
        for (const RNode* k : n->kids) node(k);
        return;
      case RNode::Alt: {
        Array<u32> jumps;
        for (u32 k = 0; k < n->kids.len; k++) {
          if (k + 1 < n->kids.len) {
            u32 split = emit({.op = OSplit});
            re->prog[split].x = re->prog.len;
            node(n->kids[k]);
            jumps.push(emit({.op = OJmp}));
            re->prog[split].y = re->prog.len;
          } else {
            node(n->kids[k]);
          }
        }
        for (u32 j : jumps) re->prog[j].x = re->prog.len;
        return;
      }
      case RNode::Group:
        if (n->group >= 0) emit({.op = OSave, .x = (u32)n->group * 2});
        node(n->kids[0]);
        if (n->group >= 0) emit({.op = OSave, .x = (u32)n->group * 2 + 1});
        return;
      case RNode::Repeat: {
        const RNode* body = n->kids[0];
        for (i32 k = 0; k < n->min; k++) node(body);
        if (n->max < 0) {
          u32 loop = emit({.op = OSplit});
          u32 start = re->prog.len;
          node(body);
          emit({.op = OJmp, .x = loop});
          u32 out = re->prog.len;
          re->prog[loop].x = n->lazy ? out : start;
          re->prog[loop].y = n->lazy ? start : out;
        } else {
          Array<u32> splits;
          for (i32 k = n->min; k < n->max; k++) {
            u32 split = emit({.op = OSplit});
            splits.push(split);
            re->prog[split].x = re->prog.len;  // body (patched for lazy below)
            node(body);
          }
          u32 out = re->prog.len;
          for (u32 sp : splits) {
            u32 body_pc = re->prog[sp].x;
            re->prog[sp].x = n->lazy ? out : body_pc;
            re->prog[sp].y = n->lazy ? body_pc : out;
          }
        }
        return;
      }
      case RNode::Look: {
        i32 mn = 0, mx = 0;
        if (n->behind) {
          width(n->kids[0], &mn, &mx);
          if (mx < 0 || mx > 64) {
            error = "lookbehind must have a bounded width";
            return;
          }
        }
        // The sub-program goes after a jump over it.
        u32 look = emit({.op = OLook, .neg = n->negate, .behind = n->behind, .min_w = mn, .max_w = mx});
        u32 skip = emit({.op = OJmp});
        re->prog[look].x = re->prog.len;
        node(n->kids[0]);
        if (n->behind) emit({.op = OEol});
        emit({.op = OMatch});
        re->prog[skip].x = re->prog.len;
        return;
      }
    }
  }
};

// The single-char matcher a pattern must start (or end before $) with, for fast rejection.
const RNode* first_matcher(const RNode* n) {
  while (n) {
    if (n->kind == RNode::Char || n->kind == RNode::Class) return n;
    if (n->kind == RNode::Group && n->kids.len) {
      n = n->kids[0];
      continue;
    }
    if (n->kind == RNode::Repeat) return n->min >= 1 ? first_matcher(n->kids[0]) : nullptr;
    if (n->kind == RNode::Cat) {
      for (const RNode* k : n->kids) {
        if (k->kind == RNode::Look || k->kind == RNode::WordB || (k->kind == RNode::Group && k->group < 0 && k->kids.len && k->kids[0]->kind == RNode::Cat && k->kids[0]->kids.len == 0))
          continue;
        return first_matcher(k);
      }
      return nullptr;
    }
    return nullptr;
  }
  return nullptr;
}

const RNode* last_matcher(const RNode* n) {
  while (n) {
    if (n->kind == RNode::Char || n->kind == RNode::Class) return n;
    if (n->kind == RNode::Group && n->kids.len) {
      n = n->kids[0];
      continue;
    }
    if (n->kind == RNode::Repeat) return n->min >= 1 ? last_matcher(n->kids[0]) : nullptr;
    if (n->kind == RNode::Cat) {
      if (!n->kids.len) return nullptr;
      n = n->kids.last();
      continue;
    }
    return nullptr;
  }
  return nullptr;
}

struct Frame {
  u32 pc;
  i32 sp;
  i32 slot;  // >= 0: restore caps[slot] = old
  i32 old;
};

struct Vm {
  static constexpr u32 kInlineStack = 64;
  const Regex* re;
  Str text;
  i32 limit;  // match end limit (text length, or the lookbehind position)
  i64 steps;
  Frame inline_stack[kInlineStack];
  u32 stack_len = 0;
  Array<Frame> heap_stack;  // overflow storage once stack depth exceeds kInlineStack

  Vm(const Regex* r, Str t, i32 lim, i64 st) : re(r), text(t), limit(lim), steps(st) {}

  void clear_stack() {
    stack_len = 0;
    heap_stack.clear();
  }
  bool stack_empty() const { return stack_len == 0 && heap_stack.len == 0; }
  void push_frame(Frame f) {
    if (heap_stack.len) {
      heap_stack.push(f);
    } else if (stack_len < kInlineStack) {
      inline_stack[stack_len++] = f;
    } else {
      heap_stack.reserve(kInlineStack * 2);
      for (u32 i = 0; i < kInlineStack; i++) heap_stack.push(inline_stack[i]);
      heap_stack.push(f);
      stack_len = 0;
    }
  }
  Frame pop_frame() {
    if (heap_stack.len) {
      Frame f = heap_stack.last();
      heap_stack.pop();
      return f;
    }
    return inline_stack[--stack_len];
  }

  bool char_at(i32 sp, u32* cp, u32* n) const {
    if (sp >= limit) return false;
    *n = utf8_decode(text.ptr + sp, (usize)(limit - sp), cp);
    return true;
  }

  bool lookaround(const Inst& in, i32 sp) {
    i32 caps[kRegexMaxGroups * 2];
    if (!in.behind) {
      Vm sub(re, text, (i32)text.len(), steps);
      bool ok = sub.run(in.x, sp, caps, false);
      steps = sub.steps;
      return ok;
    }
    // Lookbehind: the sub-pattern must match text ending exactly at sp.
    i32 s = sp;
    for (i32 k = 0; k <= in.max_w; k++) {
      if (k >= in.min_w) {
        Vm sub(re, text, sp, steps);
        bool ok = sub.run(in.x, s, caps, false);
        steps = sub.steps;
        if (ok) return true;
      }
      if (s == 0) break;
      s--;
      while (s > 0 && ((u8)text[(usize)s] & 0xC0) == 0x80) s--;
    }
    return false;
  }

  bool run(u32 pc0, i32 sp0, i32* caps, bool record) {
    for (u32 g = 0; g < kRegexMaxGroups * 2; g++) caps[g] = -1;
    clear_stack();
    push_frame({pc0, sp0, -1, 0});
    while (!stack_empty()) {
      Frame f = pop_frame();
      if (f.slot >= 0) {
        caps[f.slot] = f.old;
        continue;
      }
      u32 pc = f.pc;
      i32 sp = f.sp;
      for (;;) {
        if (--steps < 0) return false;
        const Inst& in = re->prog[pc];
        u32 cp, n;
        bool ok = true;
        switch (in.op) {
          case OChar:
            ok = char_at(sp, &cp, &n) && (cp == in.x || (re->icase && fold(cp) == fold(in.x)));
            if (ok) sp += (i32)n, pc++;
            break;
          case OAny:
            ok = char_at(sp, &cp, &n) && cp != '\n' && cp != '\r' && cp != 0x2028 && cp != 0x2029;
            if (ok) sp += (i32)n, pc++;
            break;
          case OClass:
            ok = char_at(sp, &cp, &n) && class_has(re->classes[in.x], cp, re->icase);
            if (ok) sp += (i32)n, pc++;
            break;
          case OSplit:
            push_frame({in.y, sp, -1, 0});
            pc = in.x;
            break;
          case OJmp: pc = in.x; break;
          case OSave:
            if (record) push_frame({0, 0, (i32)in.x, caps[in.x]});
            caps[in.x] = sp;
            pc++;
            break;
          case OBol:
            ok = sp == 0;
            pc++;
            break;
          case OEol:
            ok = sp == limit;
            pc++;
            break;
          case OWordB: {
            // Word characters are ASCII, so the bytes next to sp decide. Assertions see the whole
            // text, also inside a lookbehind.
            bool before = sp > 0 && is_js_word((u8)text[(usize)sp - 1]);
            bool after = sp < (i32)text.len() && is_js_word((u8)text[(usize)sp]);
            ok = (before != after) != in.neg;
            pc++;
            break;
          }
          case OLook: {
            bool found = lookaround(in, sp);
            ok = found != in.neg;
            pc++;
            break;
          }
          case OMatch:
            if (record) caps[1] = sp;
            return true;
        }
        if (!ok) break;
      }
    }
    return false;
  }
};

}  // namespace

Regex* regex_compile(Str pattern, Str flags, String* err) {
  Regex* re = heap_new<Regex>();
  for (char f : flags) {
    if (f == 'i') re->icase = true;
    else if (f != 'd' && f != 'u' && f != 'g' && f != 'y') {
      if (err) err->appendf("unsupported regex flag '%c'", f);
      heap_delete(re);
      return nullptr;
    }
  }
  Parser p{pattern, 0, re};
  RNode* root = p.parse_alt();
  if (root && !p.at_end()) root = p.fail("unmatched )");
  const char* error = p.error;
  if (root) {
    re->groups = p.next_group;
    Emitter e{re};
    e.emit({.op = OSave, .x = 0});
    e.node(root);
    e.emit({.op = OMatch});
    if (e.error) error = e.error;
    // Fast rejection data.
    if (root->kind == RNode::Cat && root->kids.len && root->kids[0]->kind == RNode::Bol) re->anchored = true;
    const RNode* f = first_matcher(root);
    const RNode* l = nullptr;
    if (root->kind == RNode::Cat && root->kids.len >= 2 && root->kids.last()->kind == RNode::Eol) {
      RNode cat;  // the pattern without its final $
      cat.kind = RNode::Cat;
      for (u32 k = 0; k + 1 < root->kids.len; k++) cat.kids.push(root->kids[k]);
      l = last_matcher(&cat);
    }
    // Map matcher nodes to their first instruction by re-emitting into a scratch program.
    auto pc_of = [&](const RNode* m) -> i32 {
      if (!m) return -1;
      for (u32 k = 0; k < re->prog.len; k++) {
        const Inst& in = re->prog[k];
        if (m->kind == RNode::Char && in.op == OChar && in.x == m->cp) return (i32)k;
        if (m->kind == RNode::Class && in.op == OClass && in.x == m->cls) return (i32)k;
      }
      return -1;
    };
    re->first = pc_of(f);
    re->last = pc_of(l);
  }
  for (RNode* n : p.all) heap_delete(n);
  if (error || !root) {
    if (err) err->appendf("%s (in /%.*s/)", error ? error : "invalid pattern", (int)pattern.len(), pattern.ptr);
    heap_delete(re);
    return nullptr;
  }
  return re;
}

void regex_free(Regex* re) { heap_delete(re); }

u32 regex_groups(const Regex* re) { return re->groups; }

static bool single_matches(const Regex* re, i32 pc, u32 cp) {
  const Inst& in = re->prog[(u32)pc];
  if (in.op == OChar) return cp == in.x || (re->icase && fold(cp) == fold(in.x));
  return class_has(re->classes[in.x], cp, re->icase);
}

bool regex_search(const Regex* re, Str text, RegexMatch* m) {
  if (re->last >= 0) {
    if (!text.len()) return false;
    usize s = text.len() - 1;
    while (s > 0 && ((u8)text[s] & 0xC0) == 0x80) s--;
    u32 cp;
    utf8_decode(text.ptr + s, text.len() - s, &cp);
    if (!single_matches(re, re->last, cp)) return false;
  }
  Vm vm{re, text, (i32)text.len(), 1000000};
  i32 caps[kRegexMaxGroups * 2];
  for (i32 start = 0; start <= (i32)text.len();) {
    bool try_here = true;
    if (re->first >= 0) {
      u32 cp = 0;
      try_here = start < (i32)text.len() && (utf8_decode(text.ptr + start, text.len() - (usize)start, &cp), single_matches(re, re->first, cp));
    }
    if (try_here && vm.run(0, start, caps, true)) {
      m->groups = re->groups;
      for (u32 g = 0; g < kRegexMaxGroups; g++) {
        bool set = g < re->groups && caps[g * 2] >= 0 && caps[g * 2 + 1] >= 0;
        m->start[g] = set ? caps[g * 2] : -1;
        m->end[g] = set ? caps[g * 2 + 1] : -1;
      }
      return true;
    }
    if (vm.steps < 0 || re->anchored || start >= (i32)text.len()) break;
    start++;
    while (start < (i32)text.len() && ((u8)text[(usize)start] & 0xC0) == 0x80) start++;
  }
  return false;
}

}  // namespace iw::model
