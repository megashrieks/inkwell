// Included in the scanner's private namespace.
constexpr auto kWordsC = make_words<128>({
    {"auto", (u8)Tok::Keyword},          {"break", (u8)Tok::Keyword},
    {"case", (u8)Tok::Keyword},          {"char", (u8)Tok::Type},
    {"const", (u8)Tok::Keyword},         {"continue", (u8)Tok::Keyword},
    {"default", (u8)Tok::Keyword},       {"do", (u8)Tok::Keyword},
    {"double", (u8)Tok::Type},           {"else", (u8)Tok::Keyword},
    {"enum", (u8)Tok::Keyword},          {"extern", (u8)Tok::Keyword},
    {"float", (u8)Tok::Type},            {"for", (u8)Tok::Keyword},
    {"goto", (u8)Tok::Keyword},          {"if", (u8)Tok::Keyword},
    {"inline", (u8)Tok::Keyword},        {"int", (u8)Tok::Type},
    {"long", (u8)Tok::Type},             {"register", (u8)Tok::Keyword},
    {"restrict", (u8)Tok::Keyword},      {"return", (u8)Tok::Keyword},
    {"short", (u8)Tok::Type},            {"signed", (u8)Tok::Type},
    {"sizeof", (u8)Tok::Keyword},        {"static", (u8)Tok::Keyword},
    {"struct", (u8)Tok::Keyword},        {"switch", (u8)Tok::Keyword},
    {"typedef", (u8)Tok::Keyword},       {"union", (u8)Tok::Keyword},
    {"unsigned", (u8)Tok::Type},         {"void", (u8)Tok::Type},
    {"volatile", (u8)Tok::Keyword},      {"while", (u8)Tok::Keyword},
    {"_Alignas", (u8)Tok::Keyword},      {"_Alignof", (u8)Tok::Keyword},
    {"_Atomic", (u8)Tok::Keyword},       {"_Bool", (u8)Tok::Type},
    {"_Complex", (u8)Tok::Type},         {"_Generic", (u8)Tok::Keyword},
    {"_Noreturn", (u8)Tok::Keyword},     {"_Static_assert", (u8)Tok::Keyword},
    {"_Thread_local", (u8)Tok::Keyword}, {"true", (u8)Tok::Constant},
    {"false", (u8)Tok::Constant},        {"NULL", (u8)Tok::Constant},
    {"nullptr", (u8)Tok::Constant},
});
constexpr auto kWordsCpp = make_words<256>({
    {"alignas", (u8)Tok::Keyword},
    {"alignof", (u8)Tok::Keyword},
    {"and", (u8)Tok::Keyword},
    {"and_eq", (u8)Tok::Keyword},
    {"asm", (u8)Tok::Keyword},
    {"auto", (u8)Tok::Keyword},
    {"bitand", (u8)Tok::Keyword},
    {"bitor", (u8)Tok::Keyword},
    {"bool", (u8)Tok::Type},
    {"break", (u8)Tok::Keyword},
    {"case", (u8)Tok::Keyword},
    {"catch", (u8)Tok::Keyword},
    {"char", (u8)Tok::Type},
    {"char8_t", (u8)Tok::Type},
    {"char16_t", (u8)Tok::Type},
    {"char32_t", (u8)Tok::Type},
    {"class", (u8)Tok::Keyword},
    {"compl", (u8)Tok::Keyword},
    {"concept", (u8)Tok::Keyword},
    {"const", (u8)Tok::Keyword},
    {"consteval", (u8)Tok::Keyword},
    {"constexpr", (u8)Tok::Keyword},
    {"constinit", (u8)Tok::Keyword},
    {"const_cast", (u8)Tok::Keyword},
    {"continue", (u8)Tok::Keyword},
    {"co_await", (u8)Tok::Keyword},
    {"co_return", (u8)Tok::Keyword},
    {"co_yield", (u8)Tok::Keyword},
    {"decltype", (u8)Tok::Keyword},
    {"default", (u8)Tok::Keyword},
    {"delete", (u8)Tok::Keyword},
    {"do", (u8)Tok::Keyword},
    {"double", (u8)Tok::Type},
    {"dynamic_cast", (u8)Tok::Keyword},
    {"else", (u8)Tok::Keyword},
    {"enum", (u8)Tok::Keyword},
    {"explicit", (u8)Tok::Keyword},
    {"export", (u8)Tok::Keyword},
    {"extern", (u8)Tok::Keyword},
    {"false", (u8)Tok::Constant},
    {"float", (u8)Tok::Type},
    {"for", (u8)Tok::Keyword},
    {"friend", (u8)Tok::Keyword},
    {"goto", (u8)Tok::Keyword},
    {"if", (u8)Tok::Keyword},
    {"inline", (u8)Tok::Keyword},
    {"int", (u8)Tok::Type},
    {"long", (u8)Tok::Type},
    {"mutable", (u8)Tok::Keyword},
    {"namespace", (u8)Tok::Keyword},
    {"new", (u8)Tok::Keyword},
    {"noexcept", (u8)Tok::Keyword},
    {"not", (u8)Tok::Keyword},
    {"not_eq", (u8)Tok::Keyword},
    {"operator", (u8)Tok::Keyword},
    {"or", (u8)Tok::Keyword},
    {"or_eq", (u8)Tok::Keyword},
    {"override", (u8)Tok::Keyword},
    {"final", (u8)Tok::Keyword},
    {"private", (u8)Tok::Keyword},
    {"protected", (u8)Tok::Keyword},
    {"public", (u8)Tok::Keyword},
    {"register", (u8)Tok::Keyword},
    {"reinterpret_cast", (u8)Tok::Keyword},
    {"requires", (u8)Tok::Keyword},
    {"return", (u8)Tok::Keyword},
    {"short", (u8)Tok::Type},
    {"signed", (u8)Tok::Type},
    {"sizeof", (u8)Tok::Keyword},
    {"static", (u8)Tok::Keyword},
    {"static_assert", (u8)Tok::Keyword},
    {"static_cast", (u8)Tok::Keyword},
    {"struct", (u8)Tok::Keyword},
    {"switch", (u8)Tok::Keyword},
    {"template", (u8)Tok::Keyword},
    {"this", (u8)Tok::Keyword},
    {"thread_local", (u8)Tok::Keyword},
    {"throw", (u8)Tok::Keyword},
    {"try", (u8)Tok::Keyword},
    {"typedef", (u8)Tok::Keyword},
    {"typeid", (u8)Tok::Keyword},
    {"typename", (u8)Tok::Keyword},
    {"union", (u8)Tok::Keyword},
    {"unsigned", (u8)Tok::Type},
    {"using", (u8)Tok::Keyword},
    {"virtual", (u8)Tok::Keyword},
    {"void", (u8)Tok::Type},
    {"volatile", (u8)Tok::Keyword},
    {"wchar_t", (u8)Tok::Type},
    {"while", (u8)Tok::Keyword},
    {"xor", (u8)Tok::Keyword},
    {"xor_eq", (u8)Tok::Keyword},
    {"u8", (u8)Tok::Type},
    {"u16", (u8)Tok::Type},
    {"u32", (u8)Tok::Type},
    {"u64", (u8)Tok::Type},
    {"i8", (u8)Tok::Type},
    {"i16", (u8)Tok::Type},
    {"i32", (u8)Tok::Type},
    {"i64", (u8)Tok::Type},
    {"f32", (u8)Tok::Type},
    {"f64", (u8)Tok::Type},
    {"usize", (u8)Tok::Type},
    {"isize", (u8)Tok::Type},
    {"true", (u8)Tok::Constant},
    {"nullptr", (u8)Tok::Constant},
    {"NULL", (u8)Tok::Constant},
});
constexpr auto kWordsPython = make_words<128>({
    {"and", (u8)Tok::Keyword},       {"as", (u8)Tok::Keyword},
    {"assert", (u8)Tok::Keyword},    {"async", (u8)Tok::Keyword},
    {"await", (u8)Tok::Keyword},     {"break", (u8)Tok::Keyword},
    {"case", (u8)Tok::Keyword},      {"class", (u8)Tok::Keyword},
    {"continue", (u8)Tok::Keyword},  {"def", (u8)Tok::Keyword},
    {"del", (u8)Tok::Keyword},       {"elif", (u8)Tok::Keyword},
    {"else", (u8)Tok::Keyword},      {"except", (u8)Tok::Keyword},
    {"finally", (u8)Tok::Keyword},   {"for", (u8)Tok::Keyword},
    {"from", (u8)Tok::Keyword},      {"global", (u8)Tok::Keyword},
    {"if", (u8)Tok::Keyword},        {"import", (u8)Tok::Keyword},
    {"in", (u8)Tok::Keyword},        {"is", (u8)Tok::Keyword},
    {"lambda", (u8)Tok::Keyword},    {"match", (u8)Tok::Keyword},
    {"nonlocal", (u8)Tok::Keyword},  {"not", (u8)Tok::Keyword},
    {"or", (u8)Tok::Keyword},        {"pass", (u8)Tok::Keyword},
    {"raise", (u8)Tok::Keyword},     {"return", (u8)Tok::Keyword},
    {"try", (u8)Tok::Keyword},       {"while", (u8)Tok::Keyword},
    {"with", (u8)Tok::Keyword},      {"yield", (u8)Tok::Keyword},
    {"False", (u8)Tok::Constant},    {"True", (u8)Tok::Constant},
    {"None", (u8)Tok::Constant},     {"NotImplemented", (u8)Tok::Constant},
    {"Ellipsis", (u8)Tok::Constant},
});
constexpr auto kWordsRust = make_words<256>({
    {"as", (u8)Tok::Keyword},       {"async", (u8)Tok::Keyword},   {"await", (u8)Tok::Keyword},
    {"break", (u8)Tok::Keyword},    {"const", (u8)Tok::Keyword},   {"continue", (u8)Tok::Keyword},
    {"crate", (u8)Tok::Keyword},    {"dyn", (u8)Tok::Keyword},     {"else", (u8)Tok::Keyword},
    {"enum", (u8)Tok::Keyword},     {"extern", (u8)Tok::Keyword},  {"fn", (u8)Tok::Keyword},
    {"for", (u8)Tok::Keyword},      {"if", (u8)Tok::Keyword},      {"impl", (u8)Tok::Keyword},
    {"in", (u8)Tok::Keyword},       {"let", (u8)Tok::Keyword},     {"loop", (u8)Tok::Keyword},
    {"match", (u8)Tok::Keyword},    {"mod", (u8)Tok::Keyword},     {"move", (u8)Tok::Keyword},
    {"mut", (u8)Tok::Keyword},      {"pub", (u8)Tok::Keyword},     {"ref", (u8)Tok::Keyword},
    {"return", (u8)Tok::Keyword},   {"self", (u8)Tok::Keyword},    {"Self", (u8)Tok::Type},
    {"static", (u8)Tok::Keyword},   {"struct", (u8)Tok::Keyword},  {"super", (u8)Tok::Keyword},
    {"trait", (u8)Tok::Keyword},    {"type", (u8)Tok::Keyword},    {"unsafe", (u8)Tok::Keyword},
    {"use", (u8)Tok::Keyword},      {"where", (u8)Tok::Keyword},   {"while", (u8)Tok::Keyword},
    {"abstract", (u8)Tok::Keyword}, {"become", (u8)Tok::Keyword},  {"box", (u8)Tok::Keyword},
    {"do", (u8)Tok::Keyword},       {"final", (u8)Tok::Keyword},   {"macro", (u8)Tok::Keyword},
    {"override", (u8)Tok::Keyword}, {"priv", (u8)Tok::Keyword},    {"typeof", (u8)Tok::Keyword},
    {"unsized", (u8)Tok::Keyword},  {"virtual", (u8)Tok::Keyword}, {"yield", (u8)Tok::Keyword},
    {"try", (u8)Tok::Keyword},      {"bool", (u8)Tok::Type},       {"char", (u8)Tok::Type},
    {"str", (u8)Tok::Type},         {"u8", (u8)Tok::Type},         {"u16", (u8)Tok::Type},
    {"u32", (u8)Tok::Type},         {"u64", (u8)Tok::Type},        {"u128", (u8)Tok::Type},
    {"usize", (u8)Tok::Type},       {"i8", (u8)Tok::Type},         {"i16", (u8)Tok::Type},
    {"i32", (u8)Tok::Type},         {"i64", (u8)Tok::Type},        {"i128", (u8)Tok::Type},
    {"isize", (u8)Tok::Type},       {"f32", (u8)Tok::Type},        {"f64", (u8)Tok::Type},
    {"true", (u8)Tok::Constant},    {"false", (u8)Tok::Constant},
});
constexpr auto kWordsGo = make_words<128>({
    {"break", (u8)Tok::Keyword},     {"default", (u8)Tok::Keyword},     {"func", (u8)Tok::Keyword},
    {"interface", (u8)Tok::Keyword}, {"select", (u8)Tok::Keyword},      {"case", (u8)Tok::Keyword},
    {"defer", (u8)Tok::Keyword},     {"go", (u8)Tok::Keyword},          {"map", (u8)Tok::Keyword},
    {"struct", (u8)Tok::Keyword},    {"chan", (u8)Tok::Keyword},        {"else", (u8)Tok::Keyword},
    {"goto", (u8)Tok::Keyword},      {"package", (u8)Tok::Keyword},     {"switch", (u8)Tok::Keyword},
    {"const", (u8)Tok::Keyword},     {"fallthrough", (u8)Tok::Keyword}, {"if", (u8)Tok::Keyword},
    {"range", (u8)Tok::Keyword},     {"type", (u8)Tok::Keyword},        {"continue", (u8)Tok::Keyword},
    {"for", (u8)Tok::Keyword},       {"import", (u8)Tok::Keyword},      {"return", (u8)Tok::Keyword},
    {"var", (u8)Tok::Keyword},       {"bool", (u8)Tok::Type},           {"byte", (u8)Tok::Type},
    {"complex64", (u8)Tok::Type},    {"complex128", (u8)Tok::Type},     {"error", (u8)Tok::Type},
    {"float32", (u8)Tok::Type},      {"float64", (u8)Tok::Type},        {"int", (u8)Tok::Type},
    {"int8", (u8)Tok::Type},         {"int16", (u8)Tok::Type},          {"int32", (u8)Tok::Type},
    {"int64", (u8)Tok::Type},        {"rune", (u8)Tok::Type},           {"string", (u8)Tok::Type},
    {"uint", (u8)Tok::Type},         {"uint8", (u8)Tok::Type},          {"uint16", (u8)Tok::Type},
    {"uint32", (u8)Tok::Type},       {"uint64", (u8)Tok::Type},         {"uintptr", (u8)Tok::Type},
    {"any", (u8)Tok::Type},          {"comparable", (u8)Tok::Type},     {"true", (u8)Tok::Constant},
    {"false", (u8)Tok::Constant},    {"nil", (u8)Tok::Constant},        {"iota", (u8)Tok::Constant},
});
constexpr auto kWordsShell = make_words<128>({
    {"if", (u8)Tok::Keyword},      {"then", (u8)Tok::Keyword},     {"elif", (u8)Tok::Keyword},
    {"elseif", (u8)Tok::Keyword},  {"else", (u8)Tok::Keyword},     {"fi", (u8)Tok::Keyword},
    {"for", (u8)Tok::Keyword},     {"foreach", (u8)Tok::Keyword},  {"while", (u8)Tok::Keyword},
    {"until", (u8)Tok::Keyword},   {"do", (u8)Tok::Keyword},       {"done", (u8)Tok::Keyword},
    {"case", (u8)Tok::Keyword},    {"esac", (u8)Tok::Keyword},     {"switch", (u8)Tok::Keyword},
    {"in", (u8)Tok::Keyword},      {"function", (u8)Tok::Keyword}, {"param", (u8)Tok::Keyword},
    {"select", (u8)Tok::Keyword},  {"time", (u8)Tok::Keyword},     {"coproc", (u8)Tok::Keyword},
    {"export", (u8)Tok::Keyword},  {"local", (u8)Tok::Keyword},    {"readonly", (u8)Tok::Keyword},
    {"return", (u8)Tok::Keyword},  {"break", (u8)Tok::Keyword},    {"continue", (u8)Tok::Keyword},
    {"declare", (u8)Tok::Keyword}, {"unset", (u8)Tok::Keyword},    {"shift", (u8)Tok::Keyword},
    {"source", (u8)Tok::Keyword},  {"exit", (u8)Tok::Keyword},     {"try", (u8)Tok::Keyword},
    {"catch", (u8)Tok::Keyword},   {"finally", (u8)Tok::Keyword},  {"throw", (u8)Tok::Keyword},
    {"trap", (u8)Tok::Keyword},    {"true", (u8)Tok::Constant},    {"false", (u8)Tok::Constant},
});
// PowerShell and POSIX test comparison/logical operators prefixed with '-'.
constexpr auto kShellOps = make_words<64>({
    {"eq", (u8)Tok::Keyword},      {"ne", (u8)Tok::Keyword},          {"lt", (u8)Tok::Keyword},
    {"le", (u8)Tok::Keyword},      {"gt", (u8)Tok::Keyword},          {"ge", (u8)Tok::Keyword},
    {"and", (u8)Tok::Keyword},     {"or", (u8)Tok::Keyword},          {"not", (u8)Tok::Keyword},
    {"xor", (u8)Tok::Keyword},     {"like", (u8)Tok::Keyword},        {"notlike", (u8)Tok::Keyword},
    {"match", (u8)Tok::Keyword},   {"notmatch", (u8)Tok::Keyword},    {"replace", (u8)Tok::Keyword},
    {"split", (u8)Tok::Keyword},   {"join", (u8)Tok::Keyword},        {"in", (u8)Tok::Keyword},
    {"notin", (u8)Tok::Keyword},   {"contains", (u8)Tok::Keyword},    {"notcontains", (u8)Tok::Keyword},
    {"is", (u8)Tok::Keyword},      {"isnot", (u8)Tok::Keyword},       {"as", (u8)Tok::Keyword},
    {"band", (u8)Tok::Keyword},    {"bor", (u8)Tok::Keyword},         {"bnot", (u8)Tok::Keyword},
});

enum ScanMode : u8 { Normal, Block, Single, Double, TripleSingle, TripleDouble, Backtick, RustRaw, CppRaw, Here };

// A mode and up to sixteen seven-bit delimiter bytes fit in the cached line state.
St delimiter_state(ScanMode m, const Lx& x, u32 from, u32 to) {
  St v = m | ((St)(to - from) << 8);
  for (u32 i = from; i < to; i++) v |= (St)(u8)x.s[i] << (13 + (i - from) * 7);
  return v;
}
bool delimiter_at(const Lx& x, u32 at, St state) {
  u32 n = (u32)(state >> 8) & 31;
  if (at > x.n || n > x.n - at) return false;
  for (u32 i = 0; i < n; i++)
    if ((u8)x.s[at + i] != ((state >> (13 + i * 7)) & 127)) return false;
  return true;
}

template <Lang L>
St lex_source(Lx& x, St st) {
  constexpr bool py = L == Lang::Python, rust = L == Lang::Rust, go = L == Lang::Go, shell = L == Lang::Shell;
  constexpr bool cc = L == Lang::C || L == Lang::Cpp;
  enum Named : u8 { NamedNone, NamedType, NamedFunc };
  u8 named = NamedNone;
  St pending = 0;
  if constexpr (shell) {
    if ((u8)st == Here) {
      u32 k = 0;
      if (st >> 127)
        while (x.at(k) == '\t') k++;
      StateBytes* spill = x.state->spill;
      u32 n = spill ? spill->size : (u32)(st >> 8) & 15;
      bool end = x.n-k == n;
      if (end && spill) end = !memcmp(x.s+k, spill->bytes(), n);
      else if (end)
        for (u32 i = 0; i < n; i++) end &= (u8)x.at(k+i) == (u8)(st >> (16+i*8));
      if (end) {
        if (spill) save_bytes(*x.state, nullptr, 0);
        x.emit(0, x.n, Tok::Keyword);
        return 0;
      }
      x.emit(0, x.n, Tok::String);
      return st;
    }
  }
  bool cmd = shell && st == Normal;
  bool after_eq = false;
  bool var_stmt = false;
  while (!x.eol()) {
    u32 a = x.i;
    char c = x.c();
    if (st == Normal) {
      if (is_space(c)) {
        if constexpr (shell) after_eq = false;
        x.i++;
        continue;
      }
      if ((!py && !shell && x.starts("//")) || (py && c == '#') ||
          (shell && c == '#' && (!a || is_space(x.at(a - 1)) || x.at(a - 1) == ';'))) {
        x.emit(a, x.n, Tok::Comment);
        break;
      }
      if (!py && !shell && x.starts("/*")) {
        x.i += 2;
        st = Block | ((St)1 << 8);
      } else if (cc && c == '#') {
        u32 directive = x.next_nonspace(a + 1);
        x.i = x.word_end(directive);
        x.emit_to_here(a, Tok::Keyword);
        if (x.word_at(directive, x.i) == Str("include")) {
          x.skip_space();
          if (x.c() == '<') {
            u32 s = x.i++;
            while (!x.eol() && x.c() != '>') x.i++;
            if (!x.eol()) x.i++;
            x.emit_to_here(s, Tok::String);
          }
        }
        continue;
      } else if (L == Lang::Cpp && (x.starts("R\"") || x.starts("u8R\"") || x.starts("uR\"") ||
                                    x.starts("UR\"") || x.starts("LR\""))) {
        u32 start = a + (c == 'R' ? 2 : x.peek() == '8' ? 4 : 3), k = start;
        while (k < x.n && k-start < 16 && x.at(k) > ' ' && x.at(k) != '(' && x.at(k) != ')' && x.at(k) != '\\') k++;
        if (x.at(k) == '(') {
          st = delimiter_state(CppRaw, x, start, k);
          x.i = k + 1;
        } else {
          x.i++;
          continue;
        }
      } else if (rust && (c == 'r' || x.starts("br"))) {
        u32 first = a + (c == 'r' ? 1 : 2), k = first;
        while (x.at(k) == '#') k++;
        if (x.at(k) == '"' && k - first <= 255) {
          st = RustRaw | (St)(k - first) << 8;
          x.i = k + 1;
        } else if (c == 'r' && x.at(a + 1) == '#') {
          x.i = x.word_end(a + 2);
          continue;
        }
      }
      if (!st && rust && c == '\'' && is_word_start(x.peek()) && x.at(x.word_end(a + 1)) != '\'') {
        x.i = x.word_end(a + 1);
        x.emit_to_here(a, Tok::Variable);
        continue;
      }
      if (!st && shell && x.starts("<<<")) {
        x.i += 3;
        x.emit_to_here(a, Tok::Keyword);
        cmd = false;
        after_eq = false;
        var_stmt = false;
        continue;
      }
      if (!st && shell && x.starts("<<")) {
        cmd = false;
        after_eq = false;
        var_stmt = false;
        x.i += 2;
        bool tabs = x.c() == '-';
        if (tabs) x.i++;
        x.emit_to_here(a, Tok::Keyword);
        x.skip_space();
        u32 start = x.i;
        u8 small[13];
        Array<u8> large;
        u32 n = 0;
        char q = 0;
        bool complete = true;
        while (!x.eol()) {
          char d = x.c();
          if (!q && (is_space(d) || strchr(";|&()<>",d))) break;
          x.i++;
          if (q && d == q) { q = 0; continue; }
          if (!q && (d == '\'' || d == '"')) { q = d; continue; }
          if (d == '\\' && q != '\'' && (!q || strchr("\\\"$\x60",x.c()))) {
            if (x.eol()) { complete = false; break; }
            d = x.c(); x.i++;
          }
          if (n < sizeof(small)) small[n] = (u8)d;
          else {
            if (n == sizeof(small)) large.append(small,n);
            large.push((u8)d);
          }
          n++;
        }
        if (x.i > start && !q && complete) {
          pending = Here | (St)tabs << 127;
          save_bytes(*x.state, large.data, large.len);
          if (!large.len) {
            pending |= (St)n << 8;
            for (u32 i = 0; i < n; i++) pending |= (St)small[i] << (16+i*8);
          }
        }
        x.emit_to_here(start, Tok::String);
        continue;
      }
      if (!st && py && is_alpha(c)) {
        u32 e = a + 1;
        if (is_alpha(x.at(e))) e++;
        if (e - a <= 2 && (x.at(e) == '"' || x.at(e) == '\'')) {
          bool prefix = true;
          for (u32 k = a; k < e; k++) prefix &= strchr("rRbBfFuU", x.s[k]) != nullptr;
          if (prefix) {
            x.i = e;
            c = x.c();
          }
        }
      }
      if (!st && shell && (x.starts("https://") || x.starts("http://"))) {
        while (!x.eol() && x.c() && !is_space(x.c()) && !strchr(";|&()<>\"'`", x.c())) x.i++;
        x.emit_to_here(a, Tok::Url);
        var_stmt = false;
        if (!after_eq) cmd = false;
        continue;
      }
      if (!st && shell && cmd && !after_eq &&
          ((c == '/' && x.peek() && !is_space(x.peek()) && !strchr(";|&()<>\"'`", x.peek())) ||
           x.starts("./") || x.starts(".\\") || x.starts("../") || x.starts("..\\"))) {
        while (!x.eol() && x.c() && !is_space(x.c()) && !strchr(";|&()<>\"'`", x.c())) x.i++;
        x.emit_to_here(a, Tok::Entity);
        cmd = false;
        var_stmt = false;
        continue;
      }
      if (!st && shell && c == '-' &&
          (!a || is_space(x.at(a - 1)) || (x.at(a - 1) && strchr(";|&(=", x.at(a - 1)))) &&
          (x.peek() == '-' || is_alpha(x.peek()))) {
        x.i++;
        while (!x.eol() && (is_word(x.c()) || x.c() == '-')) x.i++;
        Tok t = Tok::Attribute;
        if (x.s[a + 1] != '-') {
          char low[16];
          u32 n = x.i - (a + 1);
          if (n > 0 && n <= sizeof low) {
            for (u32 k = 0; k < n; k++) {
              char ch = x.s[a + 1 + k];
              low[k] = ch >= 'A' && ch <= 'Z' ? (char)(ch + 32) : ch;
            }
            if ((Tok)kShellOps.find(low, n) == Tok::Keyword) t = Tok::Keyword;
          }
        }
        x.emit_to_here(a, t);
        var_stmt = false;
        if (!after_eq) cmd = false;
        continue;
      }
      if (!st && (c == '\'' || c == '"' || ((go || shell) && c == '`'))) {
        st = c == '\'' ? Single : c == '"' ? Double : Backtick;
        x.i++;
        if (py && x.c() == c && x.peek() == c) {
          st = c == '\'' ? TripleSingle : TripleDouble;
          x.i += 2;
        }
        if constexpr (shell) {
          var_stmt = false;
          if (!after_eq) cmd = false;
        }
      }
      if (!st && shell && c == '$') {
        x.i++;
        if (x.c() == '{') {
          x.i++;
          while (!x.eol() && x.c() != '}') x.i++;
          if (!x.eol()) x.i++;
        } else if (is_word(x.c())) {
          x.i = x.word_end(x.i);
          if (x.c() == ':' && is_word_start(x.peek())) x.i = x.word_end(x.i + 1);
        } else if (x.c() && strchr("?#*@!-$", x.c()))
          x.i++;
        x.emit_to_here(a, Tok::Variable);
        var_stmt = cmd && !after_eq;
        if (!after_eq) cmd = false;
        continue;
      }
      if (!st && is_word_start(c)) {
        x.i = x.word_end(x.i);
        if constexpr (shell) {
          if ((cmd && !after_eq) || named == NamedFunc)
            while (x.c() == '-' && is_word(x.peek())) x.i = x.word_end(x.i + 1);
        }
        u32 n = x.i - a;
        const auto& table = []() -> const auto& {
          if constexpr (L == Lang::C)
            return kWordsC;
          else if constexpr (L == Lang::Cpp)
            return kWordsCpp;
          else if constexpr (py)
            return kWordsPython;
          else if constexpr (rust)
            return kWordsRust;
          else if constexpr (go)
            return kWordsGo;
          else
            return kWordsShell;
        }();
        bool shell_after_sep =
            shell && a > 0 && x.at(a - 1) && strchr("/\\.-", x.at(a - 1)) != nullptr;
        bool shell_path_part =
            shell_after_sep || (shell && (x.c() == '/' || x.c() == '\\' || x.c() == '.'));
        Tok t = shell_path_part ? Tok::Text : (Tok)table.find(x.s + a, n);
        if (t == Tok::Text) {
          if (named == NamedType)
            t = Tok::Type;
          else if (shell && x.c() == '=') {
            t = Tok::Variable;
            if (cmd) after_eq = true;
          } else if (named == NamedFunc || (shell && cmd && !after_eq && !shell_after_sep) ||
                     x.at(x.next_nonspace(x.i)) == '(' || (rust && x.c() == '!'))
            t = Tok::Entity;
          else if constexpr (cc || rust || py) {
            if (c >= 'A' && c <= 'Z') {
              if (!((cc || rust) && a > 0 && x.s[a - 1] == '.'))
                for (u32 k = a + 1; k < x.i; k++)
                  if (x.s[k] >= 'a' && x.s[k] <= 'z') {
                    t = Tok::Type;
                    break;
                  }
            } else if constexpr (cc) {
              if (n >= 3 && x.s[x.i - 1] == 't' && x.s[x.i - 2] == '_' && (!a || x.s[a - 1] != '.'))
                t = Tok::Type;
            }
          }
        } else if constexpr (L == Lang::Cpp) {
          if (t == Tok::Type && n == 2 && c == 'u' && x.s[a + 1] == '8' &&
              (x.c() == '"' || x.c() == '\''))
            t = Tok::Text;
        }
        named = NamedNone;
        if constexpr (shell) {
          var_stmt = false;
          if (t == Tok::Keyword) {
            Str w = x.word_at(a, x.i);
            if (w == Str("function")) {
              named = NamedFunc;
              cmd = false;
            } else if (w == Str("if") || w == Str("elif") || w == Str("elseif") || w == Str("else") ||
                       w == Str("then") || w == Str("while") || w == Str("until") || w == Str("do") ||
                       (cmd && (w == Str("time") || w == Str("coproc")))) {
              cmd = true;
            } else {
              cmd = false;
            }
          } else if (!after_eq) {
            cmd = false;
          }
        } else if (t == Tok::Keyword) {
          Str w = x.word_at(a, x.i);
          if constexpr (L == Lang::C) {
            if (w == Str("struct") || w == Str("enum") || w == Str("union")) named = NamedType;
          } else if constexpr (L == Lang::Cpp) {
            if (w == Str("class") || w == Str("struct") || w == Str("enum") || w == Str("union") ||
                w == Str("typename") || w == Str("concept"))
              named = NamedType;
          } else if constexpr (py) {
            if (w == Str("def")) named = NamedFunc;
            else if (w == Str("class")) named = NamedType;
          } else if constexpr (rust) {
            if (w == Str("fn")) named = NamedFunc;
            else if (w == Str("struct") || w == Str("enum") || w == Str("trait") || w == Str("type"))
              named = NamedType;
          } else if constexpr (go) {
            if (w == Str("func")) named = NamedFunc;
            else if (w == Str("type") || w == Str("struct")) named = NamedType;
          }
        }
        x.emit_to_here(a, t);
        continue;
      }
      if (!st && is_digit(c)) {
        x.i = scan_number_end(x, a, !shell, L == Lang::Cpp);
        if (cc || rust || go) x.i = x.word_end(x.i);
        x.emit_to_here(a, Tok::Constant);
        if constexpr (shell) {
          var_stmt = false;
          if (!after_eq) cmd = false;
        }
        continue;
      }
      if (!st) {
        x.i++;
        named = NamedNone;
        if constexpr (shell) {
          if (c == ';' || c == '(' || c == '{') {
            cmd = true;
            after_eq = false;
            var_stmt = false;
          } else if (c == '|' || c == '&') {
            x.emit_to_here(a, Tok::Keyword);
            cmd = true;
            after_eq = false;
            var_stmt = false;
          } else if (c == '=') {
            x.emit_to_here(a, Tok::Keyword);
            if (var_stmt && !after_eq && is_space(x.c())) cmd = true;
            var_stmt = false;
          } else if (c && strchr("+*%=!<>^~", c)) {
            x.emit_to_here(a, Tok::Keyword);
            var_stmt = false;
          } else if (c == ')' || c == '}' || c == '[' || c == '/' || c == '\\' || c == '.') {
            cmd = false;
            var_stmt = false;
          } else {
            var_stmt = false;
          }
        } else {
          if (c && strchr("+-*/%=!<>|&^~", c)) x.emit_to_here(a, Tok::Keyword);
        }
        continue;
      }
    }
    const u8 mode = (u8)st;
    if (mode == Block) {
      u32 depth = (u32)(st >> 8);
      while (!x.eol()) {
        if (x.starts("*/")) {
          x.i += 2;
          if (!--depth) break;
        } else if (rust && x.starts("/*")) {
          depth++;
          x.i += 2;
        } else
          x.i++;
      }
      st = depth ? Block | (St)depth << 8 : 0;
      x.emit_to_here(a, Tok::Comment);
    } else {
      char q = mode == Single || mode == TripleSingle ? '\'' : mode == Backtick ? '`' : '"';
      while (!x.eol()) {
        if (mode == CppRaw) {
          u32 n = (u32)(st >> 8) & 31;
          if (x.c() == ')' && delimiter_at(x, x.i + 1, st) && x.at(x.i + 1 + n) == '"') {
            x.i += n + 2;
            st = 0;
            break;
          }
        } else if (mode == RustRaw) {
          if (x.c() == '"') {
            u32 count = (u32)(st >> 8), k = 0;
            while (k < count && x.at(x.i + 1 + k) == '#') k++;
            if (k == count) {
              x.i += 1 + k;
              st = 0;
              break;
            }
          }
        } else if (x.c() == q) {
          if (mode != TripleSingle && mode != TripleDouble) {
            x.i++;
            st = 0;
            break;
          }
          if (x.peek() == q && x.peek(2) == q) {
            x.i += 3;
            st = 0;
            break;
          }
        } else if (x.c() == '\\' && !(go && mode == Backtick) && !(shell && mode == Single)) {
          x.i += x.peek() ? 2 : 1;
          continue;
        }
        x.i++;
      }
      x.emit_to_here(a, Tok::String);
      if (!shell && !rust && (st == Single || st == Double) && (!x.n || x.at(x.n - 1) != '\\')) st = 0;
    }
  }
  return pending ? pending : st;
}
