// flame: flame graphs and reports from collapsed stacks (what the bench executables' --sample writes,
// perf/flame.h). Built with the benchmarks (build.bat bench, ./build.sh bench).
//
//   flame html in.folded out.html [title]            interactive flame graph
//   flame diff base.folded new.folded out.html [title]  differential: red slower, blue faster
//   flame top in.folded [N]                          functions by self time
//   flame topdiff base.folded new.folded [N]         largest self time changes per function
#include "base/base.h"
#include "perf/flame.h"

#include <stdio.h>
#include <stdlib.h>

using namespace iw;

static bool load(const char* path, perf::Flame* f, bool base) {
  Array<u8> d;
  if (!file_read(cstr(path), &d)) {
    fprintf(stderr, "flame: cannot read %s\n", path);
    return false;
  }
  if (!perf::flame_add(f, Str((const char*)d.data, d.len), base)) fprintf(stderr, "flame: %s: skipped malformed lines\n", path);
  return true;
}

static bool save(const char* path, const String& s) {
  if (file_write(cstr(path), s.str().ptr, s.len())) return true;
  fprintf(stderr, "flame: cannot write %s\n", path);
  return false;
}

int main(int argc, char** argv) {
  Str cmd = argc > 1 ? cstr(argv[1]) : Str();
  perf::Flame* f = heap_new<perf::Flame>();
  int code = 0;
  if (cmd == "html" && argc >= 4) {
    if (!load(argv[2], f, false)) return 1;
    String html;
    perf::flame_html(&html, *f, cstr(argc > 4 ? argv[4] : argv[2]));
    code = save(argv[3], html) ? 0 : 1;
  } else if (cmd == "diff" && argc >= 5) {
    if (!load(argv[2], f, true) || !load(argv[3], f, false)) return 1;
    String html;
    String title;
    if (argc > 5) title.append(cstr(argv[5]));
    else title.appendf("%s vs %s", argv[3], argv[2]);
    perf::flame_html(&html, *f, title.str());
    code = save(argv[4], html) ? 0 : 1;
  } else if (cmd == "top" && argc >= 3) {
    if (!load(argv[2], f, false)) return 1;
    String out;
    perf::flame_top(&out, *f, argc > 3 ? (u32)atoi(argv[3]) : 25);
    fwrite(out.str().ptr, 1, out.len(), stdout);
  } else if (cmd == "topdiff" && argc >= 4) {
    if (!load(argv[2], f, true) || !load(argv[3], f, false)) return 1;
    String out;
    perf::flame_top(&out, *f, argc > 4 ? (u32)atoi(argv[4]) : 25);
    fwrite(out.str().ptr, 1, out.len(), stdout);
  } else {
    fprintf(stderr,
            "usage: flame html in.folded out.html [title]\n"
            "       flame diff base.folded new.folded out.html [title]\n"
            "       flame top in.folded [N]\n"
            "       flame topdiff base.folded new.folded [N]\n");
    code = 2;
  }
  heap_delete(f);
  return code;
}

// Implementation files last (unity build).
#include "perf/flame.cpp"
#include "base/base.cpp"
