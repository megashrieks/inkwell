// bench_json_parse: the JSON reader and writer (format/json.h) on a 100k-block document in the
// editor's format (paragraphs with marked text runs, headings): parsing into an arena, and writing
// it back. Reported per byte too.
#include "harness.h"
#include "format/json.h"

using namespace iw;
using namespace iw::bench;

static String bench_document() {
  String text;
  text.append("{\"type\":\"doc\",\"content\":[");
  Rng rng;
  for (u32 i = 0; i < 100000; i++) {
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
  return text;
}

BENCH(json_parse_100k_blocks) {
  String text = bench_document();
  Arena a{};
  json::Value v;
  b.metric("bytes", (f64)text.len());
  b.run([&] {
    arena_reset(a);
    IW_CHECK(json::parse(text.str(), a, &v));
  });
  b.metric("mb_per_s", (f64)text.len() / (b.stats.median * 1e-9) / (1 << 20), "MB/s");
  arena_destroy(a);
}

BENCH(json_write_100k_blocks) {
  String text = bench_document();
  Arena a{};
  json::Value v;
  IW_CHECK(json::parse(text.str(), a, &v));
  String out;
  b.run([&] {
    out.clear();
    json::write(out, v);
  });
  b.metric("mb_per_s", (f64)out.len() / (b.stats.median * 1e-9) / (1 << 20), "MB/s");
  arena_destroy(a);
}

// Implementation files last (unity build).
#include "format/json.cpp"
#include "unity_base.inc"
