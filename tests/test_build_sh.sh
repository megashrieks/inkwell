#!/bin/sh
# Tests of build.sh's job handling (tools/build_job.sh) with a fake compiler in a private directory: a stub
# source tree, the scripts copied in, and a CXX that writes placeholder objects and programs and logs
# each compile and link.
#   sh tests/test_build_sh.sh [dir]    dir: where build.sh and tools/build_job.sh come from (default: here)
# Runs on Linux, macOS and Git for Windows' sh.
set -u
cd "$(dirname "$0")/.."
ROOT=$PWD
FROM=${1:-$ROOT}
mkdir -p "$ROOT/build" || exit 1
T=$ROOT/build/shtest.$$
(umask 077; mkdir "$T") || exit 1
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/tools" "$T/src/gpu/shaders" "$T/tests/compile_fail" "$T/My App" "$T/bin" "$T/darwin"
: >"$T/src/gpu/shaders/quad.metal"
for a in gallery files editor playground spike platform_demo; do mkdir -p "$T/apps/$a"; : >"$T/apps/$a/$a.cpp"; done
cp "$FROM/build.sh" "$T/build.sh"
cp "$FROM/tools/build_job.sh" "$T/tools/build_job.sh"
: >"$T/src/inkwell.cpp"
: >"$T/tests/consumer.cpp"
: >"$T/tests/tests.cpp"
: >"$T/tests/tests_a.cpp"
: >"$T/tests/tests_b.cpp"
: >"$T/tests/compile_fail/memo_props.cpp"
: >"$T/tools/check_names.cpp"
: >"$T/tools/theme_table.cpp"
cat >"$T/tests/test_consumer_reference.py" <<'EOF'
import sys
from pathlib import Path
Path("reference-mode").write_text(sys.argv[1])
EOF
cat >"$T/tests/test_array_push_codegen.py" <<'EOF'
import sys
from pathlib import Path
Path("codegen-mode").write_text(sys.argv[1])
EOF
: >"$T/My App/main.cpp"
cat >"$T/fake_cxx" <<'EOF'
#!/bin/sh
set -e
# A stand-in for clang++: -c <src> -o <obj> [-MMD -MF <dep>] writes a placeholder object and a make-style
# dependency file (spaces escaped); other commands write a program that succeeds. --version reports clang
# $FAKE_VERSION (default 23.1.7). With FAKE_HOLD, -dumpmachine (once per build, under its lock) holds that
# directory for 2 s, and logs a build beside it.
# With FAKE_GATE=<src>, compiling that source creates $FAKE_GATE_DIR/in, then waits (up to 60 s) for
# $FAKE_GATE_DIR/open before it writes anything.
out= src= dep= prev=
for a in "$@"; do
  case "$prev" in
    -o) out=$a ;;
    -MF) dep=$a ;;
    -c) src=$a ;;
  esac
  case "$a" in
    --version) echo "clang version ${FAKE_VERSION:-23.1.7} (fake)"; exit 0 ;;
    -dumpmachine)
      if [ -n "${FAKE_HOLD:-}" ]; then
        mkdir "$FAKE_HOLD" 2>/dev/null || echo "two builds at once" >>"$FAKE_HOLD.log"
        sleep 2
        rmdir "$FAKE_HOLD" 2>/dev/null || true
      fi
      echo fake-unknown-none; exit 0 ;;
    -fsyntax-only) exit 0 ;;
  esac
  prev=$a
done
if [ -n "$src" ]; then
  if [ "$src" = "${FAKE_KILL:-}" ]; then kill -9 "$PPID"; exit 1; fi
  if [ "$src" = "${FAKE_GATE:-}" ]; then
    : >"$FAKE_GATE_DIR/in"
    n=0
    while [ ! -e "$FAKE_GATE_DIR/open" ] && [ "$n" -lt 60 ]; do sleep 1; n=$((n + 1)); done
  fi
  echo "compile $src" >>"$FAKE_LOG"
  [ -e "$src" ] || { echo "fake_cxx: no $src" >&2; exit 1; }
  echo "object of $src" >"$out"
  esc() { printf '%s' "$1" | sed 's/ /\\ /g'; }
  if [ -n "$dep" ]; then printf '%s: %s \\\n  %s\n' "$(esc "$out")" "$(esc "$src")" "$(esc "$src")" >"$dep"; fi
  exit 0
fi
echo "link $out" >>"$FAKE_LOG"
printf '#!/bin/sh\nexit 0\n' >"$out"
chmod +x "$out"
EOF
# Exercise the Darwin build path on any host, without invoking the host SDK.
cat >"$T/darwin/uname" <<'EOF'
#!/bin/sh
echo Darwin
EOF
cat >"$T/bin/xcrun" <<'EOF'
#!/bin/sh
set -eu
[ "$1" = -sdk ] && [ "$2" = macosx ] || exit 1
shift 2
case "$1" in
  metal)
    [ "$#" = 7 ] && [ "$2" = -c ] && [ -f "$3" ] &&
      [ "$4" = -I ] && [ -d "$5" ] && [ "$6" = -o ] || exit 1
    printf 'A' >"$7" ;;
  metallib)
    [ "$#" = 4 ] && [ "$(cat "$2")" = A ] && [ "$3" = -o ] || exit 1
    printf 'B' >"$4" ;;
  *) exit 1 ;;
esac
EOF
chmod +x "$T/darwin/uname" "$T/bin/xcrun" "$T/fake_cxx" "$T/build.sh"
export PATH="$T/bin:$PATH"
export CXX="$T/fake_cxx" FAKE_LOG="$T/calls.log"
unset IW_JOBS FAKE_KILL FAKE_HOLD FAKE_GATE FAKE_GATE_DIR FAKE_VERSION
FAILURES=0
fail() { echo "  FAIL $*"; FAILURES=$((FAILURES + 1)); }
run() { : >"$FAKE_LOG"; (cd "$T" && sh ./build.sh "$@") >"$T/out.log" 2>&1; }
count() { grep -c "$1" "$FAKE_LOG"; }

legacy=$T/build/debug/tests
model=$T/build/release/tests
mkdir -p "$model"
printf 'v 1 2 3\nf 1 2 3\n' >"$T/model.obj"
cp "$T/model.obj" "$model/tests_notes.obj"
run release tests && fail "linked over a standalone user model"
cmp "$T/model.obj" "$model/tests_notes.obj" || fail "changed a standalone user model"

# After tests.cpp fails to rebuild, tests.obj is gone. Unpaired files are not
# enough to migrate, but the prior flags and a surviving unit's pair are.
for f in flags.txt tests.deps tests_a.obj tests_b.deps; do echo "fixture $f" >"$model/$f"; done
run release tests && fail "accepted unrelated object and dependency names"
echo 'included header' >"$model/tests_a.deps"
cp -R "$model" "$T/expected-failed"
run release tests || fail "failed-rebuild directory with surviving unit: $(cat "$T/out.log")"
[ -f "$model" ] && [ -x "$model" ] || fail "no linked release tests"
diff -r "$T/expected-failed" "$model.legacy.1/tests" || fail "changed failed-rebuild directory"

# No other unit need have succeeded if the failed unit's own records survive.
if [ -f "$model" ]; then
  rm "$model" && mkdir "$model" || exit 1
  for f in flags.txt tests.deps tests.log tests.err; do echo "fixture $f" >"$model/$f"; done
  cp -R "$model" "$T/expected-records"
  run release tests || fail "failed-rebuild directory with compiler logs: $(cat "$T/out.log")"
  diff -r "$T/expected-records" "$model.legacy.2/tests" || fail "changed failed unit records"
fi

mkdir -p "$legacy"
for f in tests.obj tests.deps tests_old.obj tests_old.deps tests_old.log tests_old.err tests_old.mem flags.txt; do
  echo "fixture $f" >"$legacy/$f"
done
cp "$T/model.obj" "$legacy/tests_notes.obj"
echo keep >"$legacy/.personal"
run tests && fail "linked over a mixed tests directory"
grep -q 'move build/debug/tests aside' "$T/out.log" || fail "no mixed-directory diagnostic"
[ "$(cat "$legacy/.personal")" = keep ] && [ -f "$legacy/tests.obj" ] ||
  fail "changed a mixed tests directory"
rm "$legacy/.personal"
if ln -s "$T/model.obj" "$legacy/tests_link.obj" 2>/dev/null && [ -L "$legacy/tests_link.obj" ]; then
  run tests && fail "accepted symlink in legacy directory"
  [ -L "$legacy/tests_link.obj" ] && cmp "$T/model.obj" "$legacy/tests_link.obj" ||
    fail "changed symlink in legacy directory"
  rm "$legacy/tests_link.obj"
  mv "$legacy" "$T/real-tests"
  ln -s "$T/real-tests" "$legacy"
  run tests && fail "followed tests directory symlink"
  [ -L "$legacy" ] && cmp "$T/model.obj" "$legacy/tests_notes.obj" || fail "changed linked directory"
  rm "$legacy"
  mv "$T/real-tests" "$legacy"
else
  echo "  skip symlink checks (no symlink support)"
  rm -f "$legacy/tests_link.obj"
fi
cp -R "$legacy" "$T/expected"
mkdir "$legacy.legacy.1"
echo keep >"$legacy.legacy.1/tests"
echo keep >"$legacy.legacy.2"
(export PATH="$T/darwin:$PATH"; run) || fail "the full Darwin fixture: $(cat "$T/out.log")"
grep -q '0x42,' "$T/build/debug/gen/quad_metallib.h" || fail "missing fake metallib byte"
[ -f "$legacy" ] && [ -x "$legacy" ] || fail "no tests program in place of legacy objects"
diff -r "$T/expected" "$legacy.legacy.3/tests" || fail "legacy directory was not preserved intact"
[ "$(cat "$legacy.legacy.1/tests")" = keep ] && [ "$(cat "$legacy.legacy.2")" = keep ] ||
  fail "changed a preexisting backup"
run || fail "the full build: $(cat "$T/out.log")"
[ "$(cat "$T/reference-mode")" = --compiler ] || fail "full build skipped the full reference check"
[ "$(cat "$T/codegen-mode")" = --compiler ] || fail "full build skipped the array push codegen check"

# Only clang 23 or newer, like build.bat: an older CXX stops the build before any compile or link and names
# its version. Without CXX, $IW_LLVM/clang++ comes first.
(export FAKE_VERSION=20.1.8; run tests) && fail "clang 20.1.8 succeeded"
grep -qF "clang++ 23 or newer not found (skipped clang 20.1.8 from $CXX)" "$T/out.log" ||
  fail "no error naming clang 20.1.8: $(cat "$T/out.log")"
[ -s "$FAKE_LOG" ] && fail "clang 20.1.8 compiled or linked: $(cat "$FAKE_LOG")"
touch "$T/tests/tests_a.cpp"
(export FAKE_VERSION=23.1.7; run tests) || fail "clang 23.1.7: $(cat "$T/out.log")"
grep -q '^link' "$FAKE_LOG" || fail "clang 23.1.7 did not link: $(cat "$FAKE_LOG")"
mkdir -p "$T/llvm/bin"
cp "$T/fake_cxx" "$T/llvm/bin/clang++"
touch "$T/tests/tests_a.cpp"
(unset CXX; export IW_LLVM="$T/llvm/bin"; run tests) || fail "IW_LLVM without CXX: $(cat "$T/out.log")"
grep -q '^compile tests/tests_a.cpp' "$FAKE_LOG" || fail "IW_LLVM's clang++ compiled nothing: $(cat "$FAKE_LOG")"

# An invalid job count fails before any link, and never reuses the objects already there.
(export IW_JOBS=abc; run) && fail "IW_JOBS=abc succeeded"
[ "$(count '^link')" = 0 ] || fail "IW_JOBS=abc linked"
(export IW_JOBS=0; run tests) && fail "IW_JOBS=0 succeeded"

# A worker that dies without a .ok or .fail marker fails the build before the links.
touch "$T/tests/tests_a.cpp"
(export FAKE_KILL=tests/tests_a.cpp; run tests) && fail "a killed worker succeeded: $(cat "$T/out.log")"
[ "$(count '^link')" = 0 ] || fail "a killed worker's build linked"

# An app in a directory with a space: the second build compiles nothing.
run debug "My App/main.cpp" || fail "the app: $(cat "$T/out.log")"
run debug "My App/main.cpp" || fail "the app again: $(cat "$T/out.log")"
[ "$(count '^compile')" = 0 ] || fail "the unchanged app recompiled: $(cat "$FAKE_LOG")"

# A deleted test unit's object and records go.
run tests || fail "tests: $(cat "$T/out.log")"
[ "$(cat "$T/reference-mode")" = --gallery-only ] || fail "tests target skipped the guide-only check"
[ -e "$T/build/debug/units/tests_b.o" ] || fail "no tests_b.o"
rm "$T/tests/tests_b.cpp"
run tests || fail "tests without tests_b: $(cat "$T/out.log")"
for f in tests_b.o tests_b.o.d tests_b.o.cmd; do
  [ -e "$T/build/debug/units/$f" ] && fail "units/$f left behind"
done

# The output directory's lock: an flock(2) lock on build/<config>/build.lock, held through descriptor 9 by
# every process of a build, taken with flock(1) or else perl.
L=$T/build/debug
# Runs "$@" with the lock held on descriptor 9 (as build.sh takes it).
with_lock() {
  sh -c 'exec 9>"$0/build.lock"
    if command -v flock >/dev/null 2>&1; then flock 9
    else perl -e '"'"'use Fcntl ":flock"; open(my $f, ">&=", 9) or exit 2; flock($f, LOCK_EX) or exit 1'"'"'
    fi || exit 1
    exec "$@"' "$L" "$@"
}
# Runs "build.sh tests", failing $1 when it has not finished after 30 s or fails.
bounded() {
  (cd "$T" && exec sh ./build.sh tests) >"$T/out.log" 2>&1 &
  b=$!
  n=0
  while kill -0 "$b" 2>/dev/null; do
    n=$((n + 1))
    if [ "$n" -gt 30 ]; then kill "$b"; fail "$1: still waiting after 30 s"; break; fi
    sleep 1
  done
  wait "$b" || fail "$1: $(cat "$T/out.log")"
}
# Waits up to 30 s for the file $1.
await() {
  n=0
  while [ ! -e "$1" ] && [ "$n" -lt 30 ]; do sleep 1; n=$((n + 1)); done
  [ -e "$1" ]
}

# A build waits while another process holds the lock, and runs once it ends.
with_lock sleep 4 &
holder=$!
sleep 1
: >"$FAKE_LOG"
(cd "$T" && sh ./build.sh tests) >"$T/out.log" 2>&1 &
waiter=$!
sleep 2
[ -s "$FAKE_LOG" ] && fail "a build ran beside a live lock: $(cat "$FAKE_LOG")"
grep -q 'waiting for another build' "$T/out.log" || fail "no waiting message: $(cat "$T/out.log")"
wait "$holder"
wait "$waiter" || fail "the waiting build: $(cat "$T/out.log")"
grep -q '^link' "$FAKE_LOG" || fail "the waiting build did not link: $(cat "$FAKE_LOG")"

# A build whose coordinating script is killed while a compiler still runs keeps the lock until that
# compiler exits: the next build waits for it, then runs.
G=$T/gate
rm -rf "$G"
mkdir "$G"
touch "$T/tests/tests_a.cpp"
(export FAKE_GATE=tests/tests_a.cpp FAKE_GATE_DIR="$G"; cd "$T" && exec sh ./build.sh tests) >"$T/first.log" 2>&1 &
first=$!
if await "$G/in"; then
  sleep 1
  kill -9 "$first"
  wait "$first" 2>/dev/null
  : >"$FAKE_LOG"
  (cd "$T" && sh ./build.sh tests) >"$T/out.log" 2>&1 &
  waiter=$!
  sleep 3
  [ -s "$FAKE_LOG" ] && fail "a build ran beside a surviving compiler: $(cat "$FAKE_LOG")"
  grep -q 'waiting for another build' "$T/out.log" || fail "no wait for the surviving compiler: $(cat "$T/out.log")"
  : >"$G/open"
  wait "$waiter" || fail "the build after the surviving compiler: $(cat "$T/out.log")"
  head -n 1 "$FAKE_LOG" | grep -q '^compile tests/tests_a.cpp' ||
    fail "the next build ran before the surviving compiler finished: $(cat "$FAKE_LOG")"
else
  kill "$first" 2>/dev/null
  fail "the gated compile never started: $(cat "$T/first.log")"
fi

# A lock file left by a build that died locks nothing, whatever it holds (here this process's id, as a
# lock naming its owner would show when a waiting build reuses a dead build's process id).
{ sh -c 'exec 9>"$0/build.lock"
  if command -v flock >/dev/null 2>&1; then flock 9; else perl -e '"'"'use Fcntl ":flock"; open(my $f, ">&=", 9); flock($f, LOCK_EX)'"'"'; fi
  kill -9 $$' "$L"; } 2>/dev/null
printf '%s\n' "$$" >"$L/build.lock"
bounded "a dead build's lock file"
grep -q 'waiting for another build' "$T/out.log" && fail "waited for a dead build's lock file"

# Three builds at once run one at a time.
for round in 1 2 3; do
  rm -rf "$T/hold"
  : >"$T/hold.log"
  export FAKE_HOLD="$T/hold"
  pids=
  for i in 1 2 3; do
    (cd "$T" && exec sh ./build.sh tests) >"$T/contender$i.log" 2>&1 &
    pids="$pids $!"
  done
  for p in $pids; do wait "$p" || fail "round $round: a contender failed"; done
  unset FAKE_HOLD
  [ -s "$T/hold.log" ] && fail "round $round: $(sort -u "$T/hold.log")"
done

# A directory at the lock's path fails at once, naming it.
rm -f "$L/build.lock"
mkdir "$L/build.lock"
(cd "$T" && sh ./build.sh tests) >"$T/out.log" 2>&1 && fail "a directory at the lock's path succeeded"
grep -q 'build/debug/build.lock is a directory' "$T/out.log" || fail "no error for the directory: $(cat "$T/out.log")"
rmdir "$L/build.lock"

if [ "$FAILURES" != 0 ]; then echo "test_build_sh: $FAILURES failed"; exit 1; fi
echo "test_build_sh: all passed"
