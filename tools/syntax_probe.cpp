// Development-only: from a configured compiler shell in the repository root:
// clang-cl /std:c++20 /O2 /MT /DIW_DEBUG=0 /D_CRT_SECURE_NO_WARNINGS /Isrc tools\syntax_probe.cpp /Fe:build\release\syntax_probe.exe /Fo:build\release\syntax_probe.obj
// syntax_probe <language> <sample path>: print byte offsets, categories and warmed scanner measurements.
// Format regression (no target SDK or link needed):
// clang++ --target=x86_64-unknown-linux-gnu -DIW_PROBE_CHECK_FORMAT -Wformat -Werror -fsyntax-only tools/syntax_probe.cpp
#ifdef IW_PROBE_CHECK_FORMAT
extern "C" int printf(const char*, ...) __attribute__((format(printf,1,2)));
#else
#include "text/syntax.cpp"
#include "base/base.cpp"
#endif

static void print_counts(unsigned bytes, __UINT64_TYPE__ elapsed, unsigned rounds, __UINT64_TYPE__ allocations) {
  printf("],\"bytes\":%u,\"ns\":%llu,\"rounds\":%u,\"allocs\":%llu}\n", bytes,
         (unsigned long long)elapsed, rounds, (unsigned long long)allocations);
}

#ifndef IW_PROBE_CHECK_FORMAT
int main(int argc, char** argv) {
  using namespace iw;
  using namespace syntax;
  if (argc != 3) return 2;
  Array<u8> bytes;
  if (!file_read(cstr(argv[2]), &bytes)) return 1;
  Str source((const char*)bytes.data, bytes.len);
  Lang lang = lang_from_name(cstr(argv[1]));
  Array<Span> spans;
  highlight(lang, source, &spans);
  printf("{\"spans\":[");
  for (u32 i = 0; i < spans.len; i++)
    printf("%s[%u,%u,%u]", i ? "," : "", spans[i].from, spans[i].to, (u32)spans[i].tok);
  u32 rounds = 0;
  u64 alloc = heap_alloc_count(), begin = time_ns(), end;
  do {
    for (u32 i = 0; i < 64; i++) {
      spans.clear();
      highlight(lang, source, &spans);
    }
    rounds += 64;
    end = time_ns();
  } while (end - begin < 150000000);
  print_counts(bytes.len, end-begin, rounds, heap_alloc_count()-alloc);
}
#endif
