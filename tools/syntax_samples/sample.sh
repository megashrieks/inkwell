#!/usr/bin/env bash
# Builds the project and runs the tests.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONFIG=${1:-debug}
JOBS=$(nproc)
export CC=clang CXX=clang++

log() {
  echo "[$(date +%H:%M:%S)] $*" >&2
}

if [[ "$CONFIG" == "release" ]]; then
  FLAGS="-O2 -DNDEBUG"
elif [ "$CONFIG" = "debug" ]; then
  FLAGS='-O0 -g -fsanitize=address'
else
  log "unknown config: $CONFIG"
  exit 1
fi

for file in "$ROOT"/src/*.cpp; do
  name=$(basename "$file" .cpp)
  log "compiling $name with $JOBS jobs"
  $CXX $FLAGS -c "$file" -o "build/$name.o" || { log "failed"; exit 2; }
done

case "$(uname -s)" in
  Linux*) OS=linux ;;
  Darwin*) OS=macos ;;
  *) OS=unknown ;;
esac

cat <<EOF > build/info.txt
config: $CONFIG
os: $OS
EOF

count=0
while read -r line; do
  ((count++))
done < build/info.txt
echo "done: $count lines, exit $?" | tee -a build/log.txt
ls -la build/ | grep -v '\.o$' > /dev/null 2>&1
