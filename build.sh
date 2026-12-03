#!/bin/sh
# ./build.sh [Debug|Release]   build every example into build/<preset>/bin/
set -e
cd "$(dirname "$0")"
. tools/env.sh
P=${1:-Debug}
cmake --preset "$P" >/dev/null
cmake --build --preset "$P"
