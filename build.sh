#!/bin/sh
# Native inkwell build for Linux and macOS: unity builds with clang, no CMake, no third-party code.
#   ./build.sh            debug: asserts, ASan + UBSan
#   ./build.sh release    optimized
#   ./build.sh debug path/to/main.cpp   just this app, as build/debug/consumer (release also works); the
#                         library (build/<config>/inkwell.o) and the app recompile only when out of date
#   ./build.sh format-check [files...]   report formatting drift without editing (default: representative sample)
#   ./build.sh fuzz       libFuzzer targets fuzz/*_fuzz.cpp (ASan + UBSan) into build/fuzz (Linux)
#   ./build.sh bench      the benchmark executables bench/bench_*.cpp and bench/tax_*.cpp (one per file) and tools/flame.cpp:
#                         release flags with frame pointers (the sampling profiler walks them), compiled in
#                         parallel ($IW_JOBS, default the processor count up to 8) into build/release/bench;
#                         tools/perf.ps1 runs them
#   ./build.sh [release] tests [filter...] [-v]
#                         only build/<config>/tests (macOS: the metallib only when out of date), then only the
#                         tests whose names contain a filter word, all without one:
#                         ./build.sh release tests ui_anim_accordion
# Builds build/<config>/tests and runs them, and build/<config>/spike, gallery, files, editor, playground, platform_demo
# and consumer_check (Linux: X11 + OpenGL through GLX; macOS: Cocoa + Metal). The library compiles once
# (src/inkwell.cpp) and the gallery, the files app, the editor, the playground and the consumer check (tests/consumer.cpp)
# link it.
# Compiler: $CXX, else $IW_LLVM/clang++ (IW_LLVM: an LLVM bin directory), else clang++-26 down to clang++-23,
# then clang++, from PATH. Like build.bat, only clang 23 or newer: src/base/core.h needs __builtin_clear_padding.
# x86-64 Linux release and bench require x86-64-v2 (including SSE4.2 and POPCNT).
# Sanitized builds and macOS retain the compiler's default CPU target.
set -eu
APP_SOURCE=
case "${1:-}:${2:-}" in
  debug:tests|release:tests) ;;
  debug:?*|release:?*) case "$2" in /*) APP_SOURCE=$2 ;; *) APP_SOURCE=$PWD/$2 ;; esac ;;
esac
cd "$(dirname "$0")"

if [ "${1:-}" = format-check ]; then
  shift
  if [ -n "${IW_LLVM:-}" ]; then fmt=$IW_LLVM/clang-format
  elif command -v clang-format-23 >/dev/null 2>&1; then fmt=clang-format-23
  else fmt=clang-format
  fi
  version=$("$fmt" --version) || { echo "Set IW_LLVM to the LLVM 23.1.7 bin directory." >&2; exit 1; }
  case "$version" in
    'clang-format version 23.1.7'|'clang-format version 23.1.7 '*) ;;
    *) echo "Expected clang-format 23.1.7, got '$version' from $fmt." >&2; exit 1 ;;
  esac
  if [ "$#" -eq 0 ]; then
    while IFS= read -r file || [ -n "$file" ]; do
      set -- "$@" "$file"
    done < tools/format-sample.txt
  fi
  # Prefix relative paths so even a filename starting with @ is never a response file.
  for file do
    shift
    case "$file" in /*) set -- "$@" "$file" ;; *) set -- "$@" "./$file" ;; esac
  done
  exec "$fmt" --dry-run --Werror --ferror-limit=1 --style=file:.clang-format "$@"
fi

CONFIG=debug
case "${1:-}" in
  release) CONFIG=release ;;
  fuzz) CONFIG=fuzz ;;
  bench) CONFIG=bench ;;
esac
# The tests target: the words after "tests" (filters and runner options) stay in "$@" for the runner.
TESTS_ONLY=
case "${1:-}:${2:-}" in
  tests:*) TESTS_ONLY=1; shift ;;
  debug:tests|release:tests) TESTS_ONLY=1; shift 2 ;;
esac

# The compiler (see the top): a candidate that reports an older clang is skipped and named in the error, for
# example "skipped clang 20.1.8 from clang++".
CXX_SKIPPED=
# Sets CXX to $1 when its --version reports clang 23 or newer, else adds it to CXX_SKIPPED.
cxx_candidate() {
  v=$("$1" --version 2>/dev/null | sed -n 's/.*clang version \([0-9][0-9.]*\).*/\1/p' | head -n 1)
  case "${v%%.*}" in
    ''|*[!0-9]*) CXX_SKIPPED="$CXX_SKIPPED, no clang version from $1" ;;
    *) if [ "${v%%.*}" -ge 23 ]; then CXX=$1; else CXX_SKIPPED="$CXX_SKIPPED, clang $v from $1"; fi ;;
  esac
}
if [ -n "${CXX:-}" ]; then
  c=$CXX
  CXX=
  cxx_candidate "$c"
else
  CXX=
  if [ -n "${IW_LLVM:-}" ]; then cxx_candidate "$IW_LLVM/clang++"; fi
  for c in clang++-26 clang++-25 clang++-24 clang++-23 clang++; do
    if [ -z "$CXX" ] && command -v "$c" >/dev/null 2>&1; then cxx_candidate "$c"; fi
  done
fi
if [ -z "$CXX" ]; then
  if [ -n "$CXX_SKIPPED" ]; then echo "error: clang++ 23 or newer not found (skipped ${CXX_SKIPPED#, })." >&2
  else echo "error: clang++ not found." >&2
  fi
  echo "Set CXX to a clang++ 23 or newer, or IW_LLVM to the bin directory of LLVM 23.1.7." >&2
  echo "Ubuntu 24.04: add the LLVM apt repository, then sudo apt install clang-23 lld-23 libclang-rt-23-dev (CONTRIBUTING.md)." >&2
  exit 1
fi

# Parallel jobs: $IW_JOBS, a positive integer, else the processor count; at most 8.
JOBS=${IW_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
case "$JOBS" in
  ''|*[!0-9]*) JOBS=0 ;;
esac
if [ "$JOBS" -lt 1 ]; then
  echo "error: IW_JOBS must be a positive integer, got '${IW_JOBS:-}'" >&2
  exit 1
fi
if [ "$JOBS" -gt 8 ]; then JOBS=8; fi

OUT=build/$CONFIG
# Benchmarks share the release configuration's directory (generated files).
[ "$CONFIG" = bench ] && OUT=build/release
mkdir -p "$OUT/gen"
# One build per output directory at a time: a build of the configuration in another terminal waits here
# until this one ends. The lock is an flock(2) lock on $OUT/build.lock, taken on file descriptor 9, which
# every process of the build inherits (the job workers, the compilers, the tests), so the system releases
# it only when the last of them exits, even when this script is killed first. The file itself locks
# nothing: one left by a build that died never blocks. flock(1) (util-linux) takes the lock, else perl
# (macOS has no flock(1)).
LOCK=$OUT/build.lock
if command -v flock >/dev/null 2>&1; then LOCK_TOOL=flock
elif command -v perl >/dev/null 2>&1; then LOCK_TOOL=perl
else
  echo "error: locking $LOCK needs flock (util-linux) or perl" >&2
  exit 1
fi
if [ -d "$LOCK" ]; then echo "error: $LOCK is a directory, not a lock file" >&2; exit 1; fi
exec 9>"$LOCK"
# Locks descriptor 9; with nb, fails with status 1 when another build holds it.
lock() {
  if [ "$LOCK_TOOL" = flock ]; then flock ${1:+-n} 9
  else
    perl -e 'use Fcntl ":flock"; open(my $f, ">&=", 9) or exit 2;
      flock($f, LOCK_EX | ($ARGV[0] ? LOCK_NB : 0)) and exit 0; exit($!{EWOULDBLOCK} ? 1 : 2)' "$1"
  fi
}
LOCK_RC=0
lock nb || LOCK_RC=$?
if [ "$LOCK_RC" = 1 ]; then
  echo "waiting for another build in $OUT" >&2
  LOCK_RC=0
  lock '' || LOCK_RC=$?
fi
if [ "$LOCK_RC" != 0 ]; then echo "error: cannot lock $LOCK ($LOCK_TOOL exited with $LOCK_RC)" >&2; exit 1; fi
# Debug and release check names and the docs theme table among the parallel jobs below.
case "$TESTS_ONLY$APP_SOURCE:$CONFIG" in
  1:debug|1:release) python3 tests/test_consumer_reference.py --gallery-only ;;
  :debug|:release)
    python3 tests/test_consumer_reference.py --compiler "$CXX"
    python3 tests/test_array_push_codegen.py --compiler "$CXX" ;;
  :fuzz|:bench)
    "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -Isrc tools/check_names.cpp -pthread -o "$OUT/check_names"
    "$OUT/check_names"
    "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -Isrc tools/theme_table.cpp -pthread -o "$OUT/theme_table"
    "$OUT/theme_table" --check tools/docsite/themes.js ;;
esac

FLAGS="-std=c++20 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -g -Isrc -I$OUT/gen"
# Designated initializers that leave fields zeroed are the house style for option structs.
FLAGS="$FLAGS -Wno-missing-field-initializers"
if [ "$CONFIG" = debug ]; then
  FLAGS="$FLAGS -O0 -DIW_DEBUG=1 -fsanitize=address,undefined -fsanitize-address-use-after-return=always -fno-sanitize-recover=all"
elif [ "$CONFIG" = fuzz ]; then
  FLAGS="$FLAGS -O2 -DIW_DEBUG=1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all"
elif [ "$CONFIG" = bench ]; then
  # The commit measured goes into the executables' reports (a bare token, stringified by the harness).
  COMMIT=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
  DIRTY=0
  if [ -n "$(git status --porcelain 2>/dev/null | grep -v 'bench/history.jsonl' || true)" ]; then DIRTY=1; fi
  FLAGS="$FLAGS -O2 -DIW_DEBUG=0 -fno-omit-frame-pointer -mno-omit-leaf-frame-pointer -DIW_COMMIT=$COMMIT -DIW_DIRTY=$DIRTY"
else
  FLAGS="$FLAGS -O2 -DIW_DEBUG=0"
fi
LIBS="-lpthread -lm"
case "$(uname -s):$("$CXX" -dumpmachine):$CONFIG" in
  Linux:x86_64-*:release|Linux:x86_64-*:bench)
    "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -march=x86-64 -c src/platform/x86_64_v2.cpp -o "$OUT/x86_64_v2.o"
    FLAGS="$FLAGS -march=x86-64-v2"
    LIBS="$OUT/x86_64_v2.o $LIBS" ;;
esac
# Fuzz targets are unity builds like the tests; nothing else is built in this configuration.
if [ "$CONFIG" = fuzz ]; then
  "$CXX" --version | head -n 1
  for f in fuzz/*_fuzz.cpp; do
    n=$(basename "$f" .cpp)
    "$CXX" $FLAGS "$f" -o "$OUT/$n" $LIBS
    echo "$OUT/$n"
  done
  exit 0
fi
# macOS: the unity builds are Objective-C++ (ARC) for Cocoa and Metal. The Metal shader becomes a
# metallib at build time, embedded as a byte array (no shader compiler at startup).
# The tests target and an app build keep a quad_metallib.h newer than every shader source.
if [ "$(uname)" = Darwin ]; then
  if [ -z "$TESTS_ONLY$APP_SOURCE" ] || [ ! -f "$OUT/gen/quad_metallib.h" ] ||
     [ -n "$(find src/gpu/shaders -newer "$OUT/gen/quad_metallib.h")" ]; then
    xcrun -sdk macosx metal -c src/gpu/shaders/quad.metal -I src/gpu/shaders -o "$OUT/gen/quad.air"
    xcrun -sdk macosx metallib "$OUT/gen/quad.air" -o "$OUT/gen/quad.metallib"
    {
      echo "static const unsigned char kQuadMetallib[] = {"
      od -An -tx1 -v "$OUT/gen/quad.metallib" | sed -e 's/[0-9a-f][0-9a-f]/0x&,/g'
      echo "};"
    } > "$OUT/gen/quad_metallib.h"
  fi
  FLAGS="$FLAGS -x objective-c++ -fobjc-arc"
  LIBS="$LIBS -framework Cocoa -framework CoreText -framework Metal -framework QuartzCore -framework UniformTypeIdentifiers"
fi
"$CXX" --version | head -n 1
if [ "$CONFIG" = bench ]; then
  mkdir -p "$OUT/bench"
  BLIBS="$LIBS"
  if [ "$(uname)" = Linux ]; then BLIBS="$LIBS -ldl"; fi
  export CXX FLAGS BLIBS OUT
  ls bench/bench_*.cpp bench/tax_*.cpp tools/flame.cpp | xargs -P "$JOBS" -n 1 sh -c \
    '"$CXX" $FLAGS "$0" -o "$OUT/bench/$(basename "$0" .cpp)" $BLIBS || { echo "error: $0" >&2; exit 255; }'
  echo "$(ls bench/bench_*.cpp bench/tax_*.cpp tools/flame.cpp | wc -l | tr -d ' ') executables in $OUT/bench (commit $COMMIT, dirty $DIRTY)"
  exit 0
fi
# The full build's jobs: the names check, the docs theme table check (tools/theme_table.cpp), the memo_props,
# map_count, fn_captures, class_literals, once_and_memo, editor_init and call_form compile checks, the library (src/inkwell.cpp), the
# tests' translation units (tests/tests.cpp and tests/tests_*.cpp), the gallery, files, editor, playground and consumer
# check objects, and the single-unit executables, at most $JOBS at a time, each by tools/build_job.sh with
# its output in $OUT/jobs/<job>.log; then the links. The full build compiles everything; the tests target
# and an app build skip the objects that are up to date. Every job must succeed (<job>.ok) before a link.
XLIBS="$LIBS"
# The platform layer joins the tests (its X11 tests skip without a display).
if [ "$(uname)" = Linux ]; then XLIBS="$LIBS -lX11 -ldl"; fi
UNITS=$(ls tests/tests.cpp tests/tests_*.cpp)
if [ -n "$APP_SOURCE" ]; then LIST="inkwell app"
elif [ -n "$TESTS_ONLY" ]; then LIST="$UNITS"
else LIST="inkwell gallery files editor playground consumer_check $UNITS names theme_table memo_props map_count fn_captures class_literals once_and_memo editor_init call_form spike platform_demo"
fi
IW_FORCE=
[ -z "$TESTS_ONLY$APP_SOURCE" ] && IW_FORCE=1
mkdir -p "$OUT/jobs" "$OUT/units"
# The units directory holds only the current units' objects (and their .d, .deps and .cmd records).
for o in "$OUT"/units/*.o; do
  [ -e "$o" ] || continue
  u=$(basename "$o" .o)
  [ -e "tests/$u.cpp" ] || rm -f "$o" "$o.d" "$o.deps" "$o.cmd" "$OUT/jobs/$u.log" "$OUT/jobs/$u.ok" "$OUT/jobs/$u.fail"
done
rm -f "$OUT"/jobs/*.fail "$OUT"/jobs/*.ok
export CXX FLAGS XLIBS OUT APP_SOURCE IW_FORCE
STATUS=0
printf '%s\n' $LIST | xargs -P "$JOBS" -n 1 sh tools/build_job.sh || STATUS=$?
FAILED=0
for job in $LIST; do
  n=$(basename "$job" .cpp)
  if [ -e "$OUT/jobs/$n.fail" ]; then
    echo "error: $n failed:" >&2
    cat "$OUT/jobs/$n.log" >&2
    FAILED=1
  elif [ ! -e "$OUT/jobs/$n.ok" ]; then
    echo "error: $n did not finish" >&2
    FAILED=1
  fi
done
if [ "$STATUS" != 0 ]; then
  echo "error: xargs exited with status $STATUS" >&2
  FAILED=1
fi
[ "$FAILED" = 0 ] || exit 1
# -x none: the objects are not Objective-C++ sources (macOS FLAGS select that language).
link_app() {
  "$CXX" $FLAGS -x none "$OUT/$1.o" "$OUT/inkwell.o" -o "$OUT/$2" $XLIBS
}
if [ -n "$APP_SOURCE" ]; then
  link_app consumer-main consumer
  echo "$OUT/consumer"
  exit 0
fi
[ -z "$TESTS_ONLY" ] && cat "$OUT/jobs/names.log" "$OUT/jobs/theme_table.log"
OBJS=
# Put the traced parser first when the linker coalesces shared container templates.
for u in $UNITS; do
  obj="$OUT/units/$(basename "$u" .cpp).o"
  if [ "$u" = tests/tests_markdown_parser.cpp ]; then OBJS="$obj $OBJS"; else OBJS="$OBJS $obj"; fi
done
# Older Windows builds stored their test objects at the Unix executable path.
# Keep the directory intact: even a matching .obj name can be a user's model.
is_legacy_test_dir() {
  for entry in "$OUT/tests"/* "$OUT/tests"/.[!.]* "$OUT/tests"/..?*; do
    [ ! -L "$entry" ] || return 1
    [ -e "$entry" ] || continue
    [ -f "$entry" ] || return 1
    case "${entry##*/}" in
      flags.txt|tests.obj|tests.deps|tests.mem|tests.log|tests.err) ;;
      tests_*.*)
        case "${entry##*.}" in obj|deps|mem|log|err) ;; *) return 1 ;; esac ;;
      *) return 1 ;;
    esac
  done
  [ -f "$OUT/tests/tests.obj" ] && return 0
  # A failed Windows rebuild removes tests.obj. Look for its retained build
  # records or a surviving unit's object/dependency pair, plus the saved flags.
  [ -f "$OUT/tests/flags.txt" ] || return 1
  if [ -f "$OUT/tests/tests.deps" ] && [ -f "$OUT/tests/tests.log" ] && [ -f "$OUT/tests/tests.err" ]; then
    return 0
  fi
  for obj in "$OUT/tests"/tests_*.obj; do
    [ -f "$obj" ] && [ -f "${obj%.obj}.deps" ] && return 0
  done
  return 1
}
if [ -L "$OUT/tests" ] || { [ -d "$OUT/tests" ] && ! is_legacy_test_dir; }; then
  echo "error: move $OUT/tests aside before linking; not a legacy test object directory" >&2
  exit 1
fi
if [ -d "$OUT/tests" ]; then
  # Reserve a fresh parent atomically. Never move into an existing backup.
  n=1
  while :; do
    backup=$OUT/tests.legacy.$n
    if (umask 077; mkdir "$backup") 2>/dev/null; then break; fi
    if [ ! -e "$backup" ] && [ ! -L "$backup" ]; then
      echo "error: cannot create $backup to preserve $OUT/tests" >&2
      exit 1
    fi
    n=$((n + 1))
  done
  mv "$OUT/tests" "$backup/"
  echo "preserved legacy test directory at $backup/tests"
fi
"$CXX" $FLAGS -x none $OBJS -o "$OUT/tests" $XLIBS
if [ -n "$TESTS_ONLY" ]; then
  "$OUT/tests" "$@"
  exit 0
fi
link_app gallery gallery
link_app files files
link_app editor editor
link_app playground playground
link_app consumer_check consumer_check
"$OUT/consumer_check"
"$OUT/tests"
