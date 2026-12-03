#!/bin/sh
# ./flash.sh <example> [Debug|Release]   build, flash through the ST-LINK (SWD), reset and run
#   ./flash.sh clock-pll
set -e
cd "$(dirname "$0")"
[ -n "$1" ] || { echo "usage: ./flash.sh <example> [Debug|Release]"; ls examples; exit 1; }
P=${2:-Debug}
./build.sh "$P"
. tools/env.sh
ELF="build/$P/bin/$1.elf"
[ -f "$ELF" ] || { echo "no such example: $1"; exit 1; }
STM32_Programmer_CLI -c port=SWD -w "$ELF" -v -rst ||
  STM32_Programmer_CLI -c port=SWD mode=UR -w "$ELF" -v -rst
