// Markup and prose scanners share the same output cursor with embedded languages.
St lex_line(Lang lang, Lx& x, St st);

St lex_css(Lx& x, St st) {
  u8 mode = (u8)st;
  u32 braces = (u32)(st >> 8);
  while (!x.eol()) {
    u32 a = x.i;
    char c = x.c();
    if (!mode && x.starts("/*")) {
      mode = Block;
      x.i += 2;
    }
    if (mode == Block) {
      while (!x.eol() && !x.starts("*/")) x.i++;
      if (!x.eol()) {
        x.i += 2;
        mode = 0;
      }
      x.emit_to_here(a, Tok::Comment);
      continue;
    }
    if (!mode && (c == '\'' || c == '"')) {
      mode = c == '\'' ? Single : Double;
      x.i++;
    }
    if (mode) {
      char q = mode == Single ? '\'' : '"';
      while (!x.eol()) {
        char ch = x.s[x.i++];
        if (ch == q) {
          mode = 0;
          break;
        }
        if (ch == '\\' && !x.eol()) x.i++;
      }
      x.emit_to_here(a, Tok::String);
      continue;
    }
    if (is_digit(c) || (c == '.' && is_digit(x.peek()))) {
      x.i = scan_number_end(x, c == '.' ? a + 1 : a, false, false);
      x.i = x.word_end(x.i);
      if (x.c() == '%') x.i++;
      x.emit_to_here(a, Tok::Constant);
      continue;
    }
    if (is_word_start(c) || c == '-' || c == '@' || c == '#' || c == '.') {
      x.i++;
      while (is_word(x.c()) || x.c() == '-') x.i++;
      Tok t = c == '@' ? Tok::Keyword : c == '.' || c == '#' ? Tok::Entity : !braces ? Tok::Tag : Tok::Constant;
      if (braces && c == '#' && is_hex(x.at(a + 1))) t = Tok::Constant;
      if (x.c() == '(') t = Tok::Entity;
      if (c == '-' && x.at(a + 1) == '-') t = Tok::Variable;
      x.emit_to_here(a, t);
      continue;
    }
    if (c == '{') braces++;
    if (c == '}' && braces) braces--;
    x.i++;
  }
  return mode | ((St)braces << 8);
}
bool markup_word(char c) { return is_word(c) || c == '-' || c == ':'; }
bool html_name(const Lx& x, u32 k, Str lower) {
  if (lower.len() > x.n - k) return false;
  for (u32 j = 0; j < lower.len(); j++)
    if ((x.s[k + j] | 32) != lower[j]) return false;
  u32 end = k + (u32)lower.len();
  return end == x.n || is_space(x.at(end)) || x.at(end) == '/' || x.at(end) == '>';
}
St lex_markup(Lx& x, St st, bool embed) {
  enum : u8 { Body, TagBody, Quote1, Quote2, Comment, Script, StyleBody };
  u32 header = x.state->wrapper >> 16;
  u8 mode = (u8)(header & 7), next = (u8)(header >> 3) & 7;
  St guest = st;
  while (!x.eol()) {
    u32 a = x.i;
    if (mode == Script || mode == StyleBody) {
      Str tag = mode == Script ? Str("script") : Str("style");
      u32 stop = a;
      while (stop < x.n && !(x.starts(stop, "</") && html_name(x, stop + 2, tag))) stop++;
      Lx inner{x.s + a, stop - a, 0, x.base + a, x.out, x.state};
      guest = mode == Script ? lex_js(inner, guest, false, true, kJsFrames) : lex_css(inner, guest);
      x.i = stop;
      if (x.eol()) break;
      mode = Body;
      guest = 0;
      if (x.state->spill) save_bytes(*x.state, nullptr, 0);
      continue;
    }
    if (mode == Comment || (mode == Body && x.starts("<!--"))) {
      if (mode != Comment) x.i += 4;
      while (!x.eol() && !x.starts("-->")) x.i++;
      if (x.eol())
        mode = Comment;
      else {
        x.i += 3;
        mode = Body;
      }
      x.emit_to_here(a, Tok::Comment);
      continue;
    }
    if (mode == Quote1 || mode == Quote2 || (mode == TagBody && (x.c() == '\'' || x.c() == '"'))) {
      if (mode == TagBody) {
        mode = x.c() == '\'' ? Quote1 : Quote2;
        x.i++;
      }
      char q = mode == Quote1 ? '\'' : '"';
      while (!x.eol() && x.c() != q) x.i++;
      if (!x.eol()) {
        x.i++;
        mode = TagBody;
      }
      x.emit_to_here(a, Tok::String);
      continue;
    }
    if (mode == TagBody) {
      if (x.starts("/>")) {
        x.i += 2;
        next = mode = Body;
        continue;
      }
      if (x.c() == '>') {
        x.i++;
        mode = next;
        next = Body;
        continue;
      }
      if (markup_word(x.c())) {
        while (markup_word(x.c())) x.i++;
        x.emit_to_here(a, Tok::Attribute);
      } else
        x.i++;
      continue;
    }
    if (x.c() == '<' && (is_alpha(x.peek()) || x.peek() == '/' || x.peek() == '!' || x.peek() == '?')) {
      bool close = x.peek() == '/';
      x.i += 1 + (close || x.peek() == '!' || x.peek() == '?');
      a = x.i;
      if (embed && !close) next = html_name(x, a, "script") ? Script : html_name(x, a, "style") ? StyleBody : Body;
      while (markup_word(x.c())) x.i++;
      x.emit_to_here(a, Tok::Tag);
      mode = TagBody;
      continue;
    }
    if (x.c() == '&') {
      x.i++;
      if (x.c() == '#') x.i++;
      x.i = x.word_end(x.i);
      if (x.c() == ';') {
        x.i++;
        x.emit_to_here(a, Tok::Constant);
      }
      continue;
    }
    x.i++;
  }
  x.state->wrapper = (x.state->wrapper & 65535) | ((mode | (u32)next << 3) << 16);
  return guest;
}
St lex_markdown(Lx& x, St st) {
  u32 a = x.next_nonspace(0), k = a;
  char c = x.at(a);
  if (a <= 3 && (c == '`' || c == '~'))
    while (x.at(k) == c) k++;
  u32 n = k - a;
  u32 fence = x.state->wrapper & 16383;
  if (fence) {
    u32 width = fence & 255;
    if (n >= width && c == ((fence & 256) ? '~' : '`') && x.next_nonspace(k) == x.n) {
      x.emit(a, k, Tok::String);
      x.state->wrapper = 0;
      if (x.state->spill) save_bytes(*x.state, nullptr, 0);
      return 0;
    }
    Lang lang = (Lang)((fence >> 9) & 31);
    return lang == Lang::Markdown ? 0 : lex_line(lang, x, st);
  }
  if (n >= 3) {
    u32 start = x.next_nonspace(k), end = start;
    while (end < x.n && !is_space(x.at(end))) end++;
    Lang l = lang_from_name(x.word_at(start, end));
    x.emit(a, x.n, Tok::String);
    x.state->wrapper = min(n, 255u) | (c == '~' ? 256u : 0u) | ((u32)l << 9);
    return 0;
  }
  if (c == '#' && a <= 3) {
    u32 h = a;
    while (x.at(h) == '#') h++;
    if (h - a <= 6 && (h == x.n || is_space(x.at(h)))) {
      x.emit(a, x.n, Tok::Heading);
      return 0;
    }
  }
  if (a >= 4 && a != x.n) {
    x.emit(a, x.n, Tok::String);
    return 0;
  }
  if (c == '>') {
    x.emit(a, a + 1, Tok::Tag);
    x.i = a + 1;
  }
  if ((c == '-' || c == '*' || c == '+') && is_space(x.at(a + 1))) {
    x.emit(a, a + 1, Tok::Variable);
    x.i = a + 1;
  }
  while (!x.eol()) {
    u32 begin = x.i++;
    c = x.at(begin);
    if (c == '\\' && !x.eol()) {
      x.i++;
      continue;
    }
    if (c == '[') {
      u32 end = x.i;
      while (end < x.n && end - begin < kLookahead && x.at(end) != ']') end++;
      if (x.starts(end, "](")) {
        u32 url = end + 2, stop = url;
        while (stop < x.n && stop - url < kLookahead && x.at(stop) != ')') stop++;
        if (x.at(stop) == ')') {
          x.emit(begin + 1, end, Tok::Link);
          x.emit(url, stop, Tok::Url);
          x.i = stop + 1;
        }
      }
    } else if (c == '*' || c == '_' || c == '~' || c == '`') {
      u32 count = 1;
      while (x.c() == c) {
        x.i++;
        count++;
      }
      if (c == '~' && count != 2) continue;
      u32 end = x.i;
      while (end < x.n && end - begin < kLookahead) {
        if (x.at(end) != c) {
          end++;
          continue;
        }
        u32 stop = end;
        while (x.at(stop) == c) stop++;
        if (stop - end == count) {
          x.i = stop;
          x.emit_to_here(begin, c == '`' ? Tok::String : c == '~' ? Tok::Strike : count > 1 ? Tok::Bold : Tok::Italic);
          break;
        }
        end = stop;
      }
    }
  }
  return 0;
}
