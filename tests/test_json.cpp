// format/json: parser, writer, number round trips, malformed input, depth, fuzzing, throughput.
#include "model_test_util.h"
#include "format/json.h"

namespace iw::test_json {

using namespace iw::test;

static bool parse_ok(Arena& a, Str text, json::Value* v, const json::ParseOptions& o = {}) {
  json::Error err;
  bool ok = json::parse(text, a, v, &err, o);
  if (!ok) printf("    parse error at %zu (%u:%u): %s\n", err.offset, err.line, err.column, err.message);
  return ok;
}

static String to_json(const json::Value& v, u32 indent = 0) {
  String s;
  json::write(s, v, {.indent = indent});
  return s;
}

TEST(json_parse_values_and_access) {
  Arena a{};
  json::Value v;
  REQUIRE(parse_ok(a, " {\"type\":\"doc\",\"n\":-12.5e1,\"ok\":true,\"no\":false,\"z\":null,\"list\":[1,[2,[]],{}]} ", &v));
  EXPECT(v.is_object());
  EXPECT_EQ(v.len, 6);
  EXPECT_EQ(v.find("type").string(), "doc");
  EXPECT_EQ(v.find("n").number_or(0), -125.0);
  EXPECT(v.find("ok").bool_or(false));
  EXPECT(!v.find("no").bool_or(true));
  EXPECT(v.find("z").is_null() && v.has("z"));
  EXPECT(v.find("missing").is_null() && !v.has("missing"));
  const json::Value& list = v.find("list");
  EXPECT_EQ(list.len, 3);
  EXPECT_EQ(list[0].number_or(0), 1.0);
  EXPECT_EQ(list[1][1].len, 0);
  EXPECT(list[1][1].is_array());
  EXPECT(list[2].is_object() && list[2].len == 0);
  EXPECT(list[9].is_null());
  EXPECT_EQ(to_json(v).str(), "{\"type\":\"doc\",\"n\":-125,\"ok\":true,\"no\":false,\"z\":null,\"list\":[1,[2,[]],{}]}");
  arena_destroy(a);
}

TEST(json_strings_escapes_and_utf8) {
  Arena a{};
  json::Value v;
  REQUIRE(parse_ok(a, "\"a\\\"b\\\\c\\/d\\b\\f\\n\\r\\t\\u00e9\\u20AC\\ud83d\\ude00\\u0000x\"", &v));
  const char want[] = "a\"b\\c/d\b\f\n\r\t\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\0x";
  EXPECT_EQ(v.string(), Str(want, sizeof want - 1));
  // Raw UTF-8 passes through (zero copy: the string points into the input).
  Str text = "\"caf\xC3\xA9 \xF0\x9F\x91\x8D\"";
  REQUIRE(parse_ok(a, text, &v));
  EXPECT(v.str == text.ptr + 1);
  EXPECT_EQ(v.string(), "caf\xC3\xA9 \xF0\x9F\x91\x8D");
  REQUIRE(parse_ok(a, text, &v, {.copy_strings = true}));
  EXPECT(v.str != text.ptr + 1);
  EXPECT_EQ(v.string(), "caf\xC3\xA9 \xF0\x9F\x91\x8D");

  struct Bad {
    const char* text;
    usize offset;
  };
  const Bad bad[] = {
      {"\"\\ud83d\"", 1},          // high surrogate alone
      {"\"\\ude00\"", 1},          // low surrogate alone
      {"\"\\ud83d\\u0041\"", 1},   // high surrogate + non-surrogate
      {"\"\\u12\"", 1},            // short escape
      {"\"\\x\"", 1},              // unknown escape
      {"\"a\x01\"", 2},            // raw control character
      {"\"\xC0\x80\"", 1},         // overlong
      {"\"\xED\xA0\x80\"", 1},     // UTF-8 encoded surrogate
      {"\"\xF4\x90\x80\x80\"", 1}, // above U+10FFFF
      {"\"\xE2\x82\"", 1},         // truncated sequence
      {"\"ab\x80\"", 3},           // lone continuation byte
      {"\"abc", 0},                // unterminated
      {"\"a\\\"", 0},              // unterminated after an escaped quote
      // Behavior pins for trailing-backslash error offsets (not fail-first tests for forming
      // end + 1, which neither sanitizer reports).
      {"\"\\", 0},                 // unterminated right after a backslash
      {"\"a\\", 0},                // unterminated trailing backslash
      {"\"\\n\\", 0},              // unterminated trailing backslash after an escape
  };
  for (const Bad& b : bad) {
    json::Error err;
    bool ok = json::parse(cstr(b.text), a, &v, &err);
    EXPECTF(!ok && err.offset == b.offset, "%s: ok %d offset %zu (%s), expected offset %zu", b.text, ok, err.offset, err.message, b.offset);
    EXPECT(v.is_null());
  }
  // Behavior pin: exact-length heap buffers with no trailing NUL after the backslash (not a
  // fail-first test for forming end + 1, which neither sanitizer reports).
  const Str exact[] = {Str("\"\\", 2), Str("\"a\\", 3), Str("\"\\n\\", 4), Str("\"\\\"", 3)};
  for (Str s : exact) {
    char* buf = (char*)heap_alloc(s.len());
    memcpy(buf, s.ptr, s.len());
    json::Error err;
    bool ok = json::parse(Str(buf, s.len()), a, &v, &err);
    EXPECT(!ok);
    EXPECT_EQ(err.offset, 0u);
    EXPECT(v.is_null());
    heap_free(buf);
  }
  // Lenient mode: unpaired surrogates and invalid bytes become U+FFFD.
  REQUIRE(parse_ok(a, "\"\\ud83dx\xC0y\\ude00\"", &v, {.replace_invalid = true}));
  EXPECT_EQ(v.string(), "\xEF\xBF\xBDx\xEF\xBF\xBDy\xEF\xBF\xBD");
  arena_destroy(a);
}

TEST(json_malformed_inputs_report_positions) {
  struct Bad {
    const char* text;
    u32 line, column;
  };
  const Bad bad[] = {
      {"", 1, 1},           {"   ", 1, 4},      {"{", 1, 2},         {"[1,]", 1, 4},       {"[1 2]", 1, 4},
      {"{\"a\"}", 1, 5},    {"{\"a\":}", 1, 6},  {"{\"a\":1,}", 1, 8}, {"{1:2}", 1, 2},      {"tru", 1, 1},
      {"nul", 1, 1},        {"01", 1, 2},        {"1.", 1, 3},        {"1.e5", 1, 3},       {"-", 1, 2},
      {"1e", 1, 3},         {"1e+", 1, 4},       {".5", 1, 1},        {"+1", 1, 1},         {"[] x", 1, 4},
      {"{}{}", 1, 3},       {"[\n1,\n2,\n]", 4, 1}, {"{\"a\":[1,{\"b\":2]}", 1, 15}, {"\xEF\xBB\xBF", 1, 4}, {"NaN", 1, 1},
      {"[Infinity]", 1, 2}, {"'a'", 1, 1},
  };
  Arena a{};
  for (const Bad& b : bad) {
    json::Value v;
    json::Error err;
    bool ok = json::parse(cstr(b.text), a, &v, &err);
    EXPECTF(!ok && err.line == b.line && err.column == b.column, "%s: ok %d at %u:%u (%s), expected %u:%u", b.text, ok,
            err.line, err.column, err.message, b.line, b.column);
  }
  json::Value v;
  EXPECT(json::parse("\xEF\xBB\xBF [true] ", a, &v));  // byte order mark skipped
  EXPECT(v.is_array() && v[0].bool_or(false));
  arena_destroy(a);
}

TEST(json_depth_limit_without_recursion) {
  Arena a{};
  String deep;
  const u32 n = 100000;
  for (u32 i = 0; i < n; i++) deep.append('[');
  for (u32 i = 0; i < n; i++) deep.append(']');
  json::Value v;
  json::Error err;
  EXPECT(!json::parse(deep.str(), a, &v, &err));
  EXPECT_EQ(cstr(err.message), "nesting too deep");
  EXPECT_EQ(err.offset, 1024);
  // A raised limit parses it; writing and comparing are iterative too.
  REQUIRE(json::parse(deep.str(), a, &v, &err, {.max_depth = n}));
  String back = to_json(v);
  EXPECT(back.str() == deep.str());
  EXPECT(json::equal(v, v));
  arena_destroy(a);
}

static u64 bits(f64 v) {
  u64 b;
  memcpy(&b, &v, 8);
  return b;
}

TEST(json_numbers_round_trip_exactly) {
  struct Row {
    f64 v;
    const char* text;
  };
  const Row rows[] = {
      {0, "0"},
      {-0.0, "-0"},
      {1, "1"},
      {-42, "-42"},
      {0.1, "0.1"},
      {1.5, "1.5"},
      {123456789, "123456789"},
      {9007199254740991.0, "9007199254740991"},
      {1e21, "1e+21"},
      {0.30000000000000004, "0.30000000000000004"},
      {5e-324, "5e-324"},
      {1.7976931348623157e308, "1.7976931348623157e+308"},
      {2.2250738585072014e-308, "2.2250738585072014e-308"},
  };
  for (const Row& r : rows) {
    String s;
    json::write_number(s, r.v);
    EXPECTF(s.str() == cstr(r.text), "write %.17g: got %s, want %s", r.v, s.c_str(), r.text);
  }
  String inf;
  json::write_number(inf, 1e308 * 10);
  EXPECT_EQ(inf.str(), "null");

  // Random bit patterns: write then parse gives the same bits back.
  Arena a{};
  Rng rng;
  u32 bad = 0, tried = 0;
  for (u32 i = 0; i < (IW_DEBUG ? 30000u : 200000u); i++) {
    u64 b = (u64)rng.next() << 32 | rng.next();
    f64 v;
    memcpy(&v, &b, 8);
    if (!(v == v) || v - v != 0) continue;  // NaN and infinities have no JSON form
    tried++;
    String s;
    json::write_number(s, v);
    json::Value back;
    if (!json::parse(s.str(), a, &back) || bits(back.num) != b) {
      if (bad++ < 5) printf("    %016llx -> %s\n", (unsigned long long)b, s.c_str());
    }
    if (i % 4096 == 0) arena_reset(a);
  }
  EXPECT_EQ(bad, 0);
  EXPECT(tried > (IW_DEBUG ? 28000u : 190000u));

  // Decimal inputs: the fast path and the slow path agree with a correctly rounded strtod.
  const char* texts[] = {"0.1", "1e22", "1e23", "123456789012345678901234567890", "9007199254740993", "1.7976931348623157e308",
                         "1e-400", "-2.5e-5", "0.000000000000000000000000000000001", "4.9406564584124654e-324",
                         "2.4703282292062327e-324", "2.4703282292062328e-324", "89255.0e-22", "7.038531e-26"};
  for (const char* t : texts) {
    json::Value v;
    REQUIRE(json::parse(cstr(t), a, &v));
    f64 want = strtod(t, nullptr);
    EXPECTF(bits(v.num) == bits(want), "%s: %.17g != %.17g", t, v.num, want);
  }
  arena_destroy(a);
}

// Numbers too large for a double are errors: an infinity has no JSON form (the writer emits null),
// so accepting one would silently change the value on the next save. Numbers too small become 0
// or a subnormal, as in JavaScript. 888888888888888884e88888 was found by the libFuzzer target.
TEST(json_numbers_out_of_range_are_rejected) {
  Arena a{};
  String digits("1");
  for (u32 i = 0; i < 400; i++) digits.append('0');  // 1e400 written out
  String digits_exp(digits.str());
  digits_exp.append("e999");
  String digits_down(digits.str());
  digits_down.append("e-100");  // 1e300
  struct Bad {
    Str text;
    usize offset;
  };
  const Bad bad[] = {
      {"888888888888888884e88888", 0},
      {"1e999", 0},
      {"-1e400", 0},
      {"1e99999999999999999999", 0},  // the exponent itself overflows any integer type
      {"-1E+99999999999999999999999999", 0},
      {"123456789012345678901234567890e300", 0},  // many digits and a huge exponent
      {"1.7976931348623159e308", 0},              // rounds up past the largest double
      {"0.00000000000000000001e330", 0},          // 1e310
      {digits.str(), 0},
      {digits_exp.str(), 0},
      {"[1, 2e400]", 4},
      {"{\"a\": -1e309}", 6},
  };
  for (const Bad& b : bad) {
    json::Value v;
    json::Error err;
    bool ok = json::parse(b.text, a, &v, &err);
    EXPECTF(!ok && err.offset == b.offset && cstr(err.message) == Str("number out of range"), "%.40s: ok %d offset %zu (%s)",
            b.text.ptr, ok, err.offset, ok ? "" : err.message);
    EXPECT(v.is_null());
  }
  struct Good {
    Str text;
    f64 want;
  };
  const Good good[] = {
      {"1.7976931348623157e308", 1.7976931348623157e308},
      {"1.7976931348623158e308", 1.7976931348623157e308},  // rounds down to the largest double
      {"-1.7976931348623157e308", -1.7976931348623157e308},
      {"1e-400", 0.0},
      {"-1e-400", -0.0},
      {"1e-99999999999999999999", 0.0},
      {"0e99999999999999999999", 0.0},
      {"5e-324", 5e-324},
      {"2.2250738585072011e-308", 2.2250738585072011e-308},  // subnormal
      {digits_down.str(), 1e300},
  };
  for (const Good& g : good) {
    json::Value v;
    json::Error err;
    bool ok = json::parse(g.text, a, &v, &err);
    EXPECTF(ok && v.is_number() && bits(v.num) == bits(g.want), "%.40s: ok %d (%s) %.17g", g.text.ptr, ok, ok ? "" : err.message,
            v.num);
    // Whatever parses survives a round trip through the writer unchanged.
    String s = to_json(v);
    json::Value back;
    EXPECTF(json::parse(s.str(), a, &back) && back.is_number() && bits(back.num) == bits(v.num), "%.40s -> %s", g.text.ptr, s.c_str());
  }
  arena_destroy(a);
}

TEST(json_writer_compact_pretty_and_streaming) {
  Arena a{};
  json::Value v;
  REQUIRE(parse_ok(a, "{\"a\":[1,2,{\"b\":null}],\"c\":{},\"d\":[],\"e\":\"x\\ny\"}", &v));
  EXPECT_EQ(to_json(v, 2).str(),
            "{\n  \"a\": [\n    1,\n    2,\n    {\n      \"b\": null\n    }\n  ],\n  \"c\": {},\n  \"d\": [],\n  \"e\": \"x\\ny\"\n}");

  String out;
  json::Writer w{&out};
  w.begin_object();
  w.key("type");
  w.string("text");
  w.key("text");
  w.string("quote \" back \\ tab \t ctl \x01 del \x7F bad \xFF ok \xC3\xA9");
  w.key("marks");
  w.begin_array();
  w.raw("{\"type\":\"strong\"}");
  w.number(2.5);
  w.boolean(false);
  w.null();
  w.end_array();
  w.end_object();
  EXPECT_EQ(out.str(),
            "{\"type\":\"text\",\"text\":\"quote \\\" back \\\\ tab \\t ctl \\u0001 del \x7F bad \xEF\xBF\xBD ok \xC3\xA9\","
            "\"marks\":[{\"type\":\"strong\"},2.5,false,null]}");
  EXPECT(w.stack.empty());
  json::Value back;
  EXPECT(json::parse(out.str(), a, &back));

  String ascii;
  json::write_string(ascii, "\xC3\xA9\xF0\x9F\x98\x80", true);
  EXPECT_EQ(ascii.str(), "\"\\u00e9\\ud83d\\ude00\"");
  REQUIRE(json::parse(ascii.str(), a, &back));
  EXPECT_EQ(back.string(), "\xC3\xA9\xF0\x9F\x98\x80");
  arena_destroy(a);
}

// Random DOMs: write (compact and pretty) and parse back to an equal value.
static json::Value random_value(Arena& a, Rng& rng, u32 depth) {
  u32 k = rng.below(depth > 4 ? 4 : 6);
  switch (k) {
    case 0: return json::Value();
    case 1: return json::make_bool(rng.below(2) != 0);
    case 2: {
      f64 n = rng.below(2) ? (f64)(i32)rng.next() : (f64)rng.next() / (f64)(rng.next() | 1) * (rng.below(2) ? 1e-30 : 1e30);
      return json::make_number(n);
    }
    case 3: {
      char buf[16];
      u32 len = rng.below(sizeof buf);
      static const char* pieces[] = {"a", "\"", "\\", "\n", "\x01", "\xC3\xA9", "\xF0\x9F\x98\x80", " ", "/"};
      String s;
      for (u32 i = 0; i < len; i++) s.append(cstr(pieces[rng.below(IW_COUNT(pieces))]));
      (void)buf;
      return json::make_string(a, s.str());
    }
    case 4: {
      json::Value items[6];
      u32 n = rng.below(6);
      for (u32 i = 0; i < n; i++) items[i] = random_value(a, rng, depth + 1);
      return json::make_array(a, Slice<const json::Value>(items, n));
    }
    default: {
      json::Member members[5];
      u32 n = rng.below(5);
      static const char* keys[] = {"type", "attrs", "content", "", "k\"ey"};
      for (u32 i = 0; i < n; i++) members[i] = {cstr(keys[rng.below(5)]), random_value(a, rng, depth + 1)};
      return json::make_object(a, Slice<const json::Member>(members, n));
    }
  }
}

TEST(json_random_documents_round_trip) {
  Arena a{};
  Rng rng;
  rng.state = 42;
  u32 bad = 0;
  for (u32 i = 0; i < 3000; i++) {
    json::Value v = random_value(a, rng, 0);
    for (u32 indent = 0; indent <= 2; indent += 2) {
      String s = to_json(v, indent);
      json::Value back;
      if (!json::parse(s.str(), a, &back) || !json::equal(v, back)) {
        if (bad++ < 3) printf("    round trip failed: %s\n", s.c_str());
      }
    }
  }
  EXPECT_EQ(bad, 0);
  arena_destroy(a);
}

// Mutated documents (flipped, deleted, inserted and truncated bytes) never crash; whatever parses
// writes back to text that parses to an equal value.
TEST(json_fuzz_mutations_never_crash) {
  Arena a{};
  Rng rng;
  rng.state = 7;
  const char* seeds[] = {
      "{\"type\":\"doc\",\"content\":[{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"h\\u00e9llo \\ud83d\\ude00\"}]}]}",
      "[1,-2.5e-3,true,false,null,\"\\\"\\\\\\/\\b\\f\\n\\r\\t\",{\"a\":[[]],\"b\":{}}]",
      "{\"attrs\":{\"level\":2,\"colwidth\":[100,0,250],\"src\":\"data:image/png;base64,AAAA\"}}",
  };
  u32 parsed = 0, rejected = 0, bad = 0;
  for (u32 iter = 0; iter < 60000; iter++) {
    const char* seed = seeds[iter % IW_COUNT(seeds)];
    char buf[256];
    usize n = strlen(seed);
    memcpy(buf, seed, n);
    for (u32 m = 1 + rng.below(4); m > 0; m--) {
      u32 op = rng.below(4);
      u32 at = n ? rng.below((u32)n) : 0;
      if (op == 0 && n) {
        buf[at] = (char)rng.below(256);
      } else if (op == 1 && n) {
        memmove(buf + at, buf + at + 1, n - at - 1);
        n--;
      } else if (op == 2 && n + 1 < sizeof buf) {
        memmove(buf + at + 1, buf + at, n - at);
        static const char inserts[] = "{}[],:\"\\0123456789eE.-+tfnu \x80\xC3\xED\xF0";
        buf[at] = inserts[rng.below(sizeof inserts - 1)];
        n++;
      } else {
        n = at;
      }
    }
    json::Value v;
    json::Error err;
    if (json::parse(Str(buf, n), a, &v, &err)) {
      parsed++;
      String s = to_json(v);
      json::Value back;
      if (!json::parse(s.str(), a, &back) || !json::equal(v, back)) bad++;
    } else {
      rejected++;
      if (err.offset > n || err.line == 0 || err.column == 0) bad++;
    }
    if (iter % 1024 == 0) arena_reset(a);
  }
  EXPECT_EQ(bad, 0);
  EXPECT(parsed > 1000 && rejected > 1000);
  arena_destroy(a);
}

// Throughput on an editor-like document: 100k blocks with marks and attrs (about 19 MB; 10k in debug).
TEST(json_bench_parse_and_write) {
  String text;
  text.append("{\"type\":\"doc\",\"content\":[");
  Rng rng;
  const u32 blocks = IW_DEBUG ? 10000 : 100000;
  for (u32 i = 0; i < blocks; i++) {
    if (i) text.append(',');
    if (i % 10 == 0) {
      text.appendf("{\"type\":\"heading\",\"attrs\":{\"level\":%u},\"content\":[{\"type\":\"text\",\"text\":\"Heading %u\"}]}", 1 + i % 3, i);
    } else {
      text.appendf("{\"type\":\"paragraph\",\"content\":[{\"type\":\"text\",\"text\":\"Paragraph %u with some text, \"},"
                   "{\"type\":\"text\",\"marks\":[{\"type\":\"strong\"}],\"text\":\"bold %u\"},"
                   "{\"type\":\"text\",\"text\":\" and caf\\u00e9 \\\"quoted\\\" tail.\"}]}",
                   i, rng.below(1000));
    }
  }
  text.append("]}");
  Arena a{};
  json::Value v;
  REQUIRE(json::parse(text.str(), a, &v));
  REQUIRE_EQ(v.find("content").len, blocks);
  f64 mb = (f64)text.len() / (1024.0 * 1024.0);
  f64 parse_ns = best_ns(5, [&] {
    arena_reset(a);
    json::parse(text.str(), a, &v);
  });
  String out;
  f64 write_ns = best_ns(5, [&] {
    out.clear();
    json::write(out, v);
  });
  json::Value back;
  EXPECT(json::parse(out.str(), a, &back) && json::equal(v, back));
  bench("json: %.1f MB, parse %.2f ms (%.0f MB/s), write %.2f ms (%.0f MB/s), arena %.1f MB", mb, parse_ns * 1e-6,
        mb / (parse_ns * 1e-9), write_ns * 1e-6, (f64)out.len() / (1024.0 * 1024.0) / (write_ns * 1e-9), (f64)a.peak / (1024.0 * 1024.0));
  arena_destroy(a);
}

}  // namespace iw::test_json
