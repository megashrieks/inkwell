#!/bin/sh
# One job of build.sh (run in parallel by xargs): its output goes to $OUT/jobs/<name>.log, and
# $OUT/jobs/<name>.ok marks a success, $OUT/jobs/<name>.fail a failure. Environment from build.sh: CXX,
# FLAGS, XLIBS, OUT, APP_SOURCE and IW_FORCE (set: compile even when up to date).
#   sh tools/build_job.sh tests/tests_ui.cpp    a tests translation unit, into $OUT/units/tests_ui.o
#   sh tools/build_job.sh inkwell               the library src/inkwell.cpp into $OUT/inkwell.o
#   sh tools/build_job.sh gallery               apps/gallery/gallery.cpp into $OUT/gallery.o (playground, files, editor alike)
#   sh tools/build_job.sh consumer_check        tests/consumer.cpp into $OUT/consumer_check.o
#   sh tools/build_job.sh app                   $APP_SOURCE into $OUT/consumer-main.o
#   sh tools/build_job.sh spike                 apps/spike/spike.cpp into $OUT/spike (platform_demo alike)
#   sh tools/build_job.sh names                 the source name check (tools/check_names.cpp)
#   sh tools/build_job.sh theme_table           tools/docsite/themes.js against the library's table (tools/theme_table.cpp)
#   sh tools/build_job.sh memo_props            the compile check tests/compile_fail/memo_props.cpp (map_count, fn_captures, class_literals, once_and_memo, editor_init and call_form alike)
job=$1
name=$(basename "$job" .cpp)
# The files a make-style dependency file (-MMD -MF) lists after its target, one per line: continuation
# lines joined, 2n+1 backslashes before a space as n backslashes and the space (2n: n backslashes, then a
# separator), "\#" as "#" and "$$" as "$".
DEPFILE_AWK='
function rep(ch, m,   r) { r = ""; while (m-- > 0) r = r ch; return r }
{ sub(/\r$/, "") }
/\\$/ { text = text substr($0, 1, length($0) - 1) " "; next }
{ text = text $0 " " }
END {
  if (!match(text, /:[ \t]/)) exit
  s = substr(text, RSTART + 1); n = length(s); k = 1; cur = ""
  while (k <= n) {
    c = substr(s, k, 1)
    if (c == "\\") {
      b = 0
      while (k + b <= n && substr(s, k + b, 1) == "\\") b++
      nx = substr(s, k + b, 1)
      if (nx == " ") { cur = cur rep("\\", int(b / 2)); k += b; if (b % 2) { cur = cur " "; k++ } }
      else if (nx == "#") { cur = cur rep("\\", b - 1) "#"; k += b + 1 }
      else { cur = cur rep("\\", b); k += b }
      continue
    }
    if (c == "$" && substr(s, k + 1, 1) == "$") { cur = cur "$"; k += 2; continue }
    if (c == " " || c == "\t") { if (cur != "") print cur; cur = ""; k++; continue }
    cur = cur c; k++
  }
  if (cur != "") print cur
}'
# Compiles $1 into the object $2, unless the object is newer than every file of its last dependency list
# ($2.d, from -MMD) and the command matches the last one ($2.cmd).
compile() {
  cmd="$CXX $FLAGS -c $1 -o $2"
  if [ -z "${IW_FORCE:-}" ] && [ -f "$2" ] && [ -f "$2.d" ] && [ -f "$2.cmd" ] &&
     [ "$(cat "$2.cmd")" = "$cmd" ]; then
    stale=
    awk "$DEPFILE_AWK" "$2.d" > "$2.deps" || stale=1
    while IFS= read -r dep; do
      if [ ! -e "$dep" ] || [ "$dep" -nt "$2" ]; then stale=1; break; fi
    done < "$2.deps"
    for dep in build.sh tools/build_job.sh; do
      [ "$dep" -nt "$2" ] && stale=1
    done
    if [ -z "$stale" ]; then echo "up to date: $2"; return 0; fi
  fi
  rm -f "$2" "$2.d" "$2.deps" "$2.cmd"
  "$CXX" $FLAGS -MMD -MF "$2.d" -c "$1" -o "$2" && printf '%s\n' "$cmd" > "$2.cmd"
}
run() {
  case "$job" in
    names)
      "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -Isrc tools/check_names.cpp -pthread -o "$OUT/check_names" &&
        "$OUT/check_names" ;;
    theme_table)
      "$CXX" -std=c++20 -O2 -Wall -Wextra -Werror -Isrc tools/theme_table.cpp -pthread -o "$OUT/theme_table" &&
        "$OUT/theme_table" --check tools/docsite/themes.js ;;
    memo_props|map_count|fn_captures|class_literals|once_and_memo|editor_init|call_form)
      "$CXX" $FLAGS -fsyntax-only -Xclang -verify -Xclang -verify-ignore-unexpected=note tests/compile_fail/$job.cpp ;;
    inkwell)
      compile src/inkwell.cpp "$OUT/inkwell.o" ;;
    gallery|playground|files|editor)
      compile "apps/$job/$job.cpp" "$OUT/$job.o" ;;
    consumer_check)
      compile tests/consumer.cpp "$OUT/consumer_check.o" ;;
    app)
      compile "$APP_SOURCE" "$OUT/consumer-main.o" ;;
    tests/*.cpp)
      if [ "$name" = tests_markdown_parser ]; then FLAGS="$FLAGS -fsanitize-coverage=trace-pc"; fi
      compile "$job" "$OUT/units/$name.o" ;;
    *)
      "$CXX" $FLAGS "apps/$job/$job.cpp" -o "$OUT/$job" $XLIBS ;;
  esac
}
rm -f "$OUT/jobs/$name.ok" "$OUT/jobs/$name.fail"
if run >"$OUT/jobs/$name.log" 2>&1; then : >"$OUT/jobs/$name.ok"; else : >"$OUT/jobs/$name.fail"; fi
