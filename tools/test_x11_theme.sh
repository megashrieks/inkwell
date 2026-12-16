#!/bin/sh
# Run a tests/x11_theme_live.cpp binary against disposable servers, never the desktop or session bus.
# From the repo root: mkdir -p build && clang++-23 -std=c++20 -DIW_DEBUG=1 -O0 -fsanitize=address,undefined \
#   -Isrc tests/x11_theme_live.cpp -pthread -lX11 -ldl -o build/theme-probe && sh tools/test_x11_theme.sh build/theme-probe
# To run the owned-cut regression instead, pass the compiled tests binary as a second argument.
set -eu
test "$(id -u)" != 0
probe=$(realpath "${1:?pass the compiled x11_theme_live probe}")
runner=
if [ "$#" = 2 ]; then runner=$(realpath "$2"); fi
umask 077
mkdir -p build
fixture="$PWD/build/theme-fixture-$$"
mkdir "$fixture"
xpid= bpid=
cleanup() {
  for pid in "$bpid" "$xpid"; do
    if [ -n "$pid" ]; then kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; fi
  done
  rm -rf "$fixture"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
export HOME="$fixture" XDG_RUNTIME_DIR="$fixture" XDG_CONFIG_HOME="$fixture" TMPDIR="$fixture"
unset GTK_THEME WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS SESSION_MANAGER
number=$((2000 + $$ % 30000))
test ! -e "/tmp/.X11-unix/X$number"
test ! -e "/tmp/.X$number-lock"
if grep -q "X$number$" /proc/net/unix; then exit 1; fi
export DISPLAY=:$number XAUTHORITY="$fixture/auth" IW_PRIVATE_THEME_FIXTURE=1
touch "$XAUTHORITY"
xauth -f "$XAUTHORITY" add "$DISPLAY" . "$(mcookie)"
Xvfb "$DISPLAY" -nolock -noreset -screen 0 640x480x24 -nolisten tcp -nolisten unix -auth "$XAUTHORITY" >"$fixture/x.log" 2>&1 &
xpid=$!
for i in $(seq 1 100); do kill -0 "$xpid"; "$probe" auth 2>/dev/null && break; sleep .05; done
kill -0 "$xpid"
"$probe" auth
if XAUTHORITY="$fixture/no-cookie" "$probe" auth 2>/dev/null; then exit 1; fi
if [ -n "$runner" ]; then
  IW_PRIVATE_CUT_FIXTURE=1 "$runner" x11_owned_cut_partial_retry -v
  exit
fi
rc=0
for mode in show nested; do
  printf '%s: ' "$mode"
  timeout 20s "$probe" "$mode" || rc=1
done
cat >"$fixture/bus.conf" <<'BUS'
<busconfig><type>session</type><listen>unix:path=bus</listen><auth>EXTERNAL</auth>
<policy context="default"><allow send_destination="*"/><allow receive_sender="*"/><allow own="*"/></policy>
</busconfig>
BUS
# No service directories or activation. The only possible portal is the probe's synthetic one.
export DBUS_SESSION_BUS_ADDRESS="unix:path=$fixture/bus"
dbus-daemon --nofork --config-file="$fixture/bus.conf" --address="$DBUS_SESSION_BUS_ADDRESS" >"$fixture/bus.log" 2>&1 &
bpid=$!
for i in $(seq 1 100); do kill -0 "$bpid" || { cat "$fixture/bus.log" >&2; exit 1; }; [ -S "$fixture/bus" ] && break; sleep .05; done
test -S "$fixture/bus"
printf 'portal: '
timeout 20s "$probe" portal || rc=1
exit "$rc"
