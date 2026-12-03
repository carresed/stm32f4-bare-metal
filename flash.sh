#!/bin/sh
# ./flash.sh <example> [Debug|Release]   build, flash, reset and run
#
# How it reaches the board, in this order:
#   1. the board runs an example with USB CDC: open its port at 1200 baud, it reboots into the
#      ST USB bootloader, then flash over USB (no BOOT0, no ST-LINK)
#   2. the board is already in the USB bootloader (BOOT0 held while pressing NRST): flash over USB
#   3. otherwise: ST-LINK over SWD
set -e
cd "$(dirname "$0")"
[ -n "$1" ] || { echo "usage: ./flash.sh <example> [Debug|Release]"; ls examples; exit 1; }
P=${2:-Debug}
./build.sh "$P"
. tools/env.sh
ELF="build/$P/bin/$1.elf"
[ -f "$ELF" ] || { echo "no such example: $1"; exit 1; }

dfu_present() { STM32_Programmer_CLI -l usb 2>/dev/null | grep -q "Device Index"; }

cdc_port() {  # serial port of a Black Pill running usb_cdc.c (product string set in usb_cdc.c)
  if [ "$(uname)" = Darwin ]; then
    ioreg -r -n "Black Pill CDC (bare metal)" -l -w0 2>/dev/null | sed -n 's/.*"IOCalloutDevice" = "\(.*\)"/\1/p' | head -1
  else
    for d in /dev/serial/by-id/*Black_Pill_CDC*; do [ -e "$d" ] && echo "$d" && break; done
  fi
}

PORT=$(cdc_port)
if [ -n "$PORT" ] && ! dfu_present; then
  echo "== $PORT: 1200 baud touch -> USB bootloader"
  if [ "$(uname)" = Darwin ]; then F=-f; else F=-F; fi
  if ! stty $F "$PORT" 1200 2>/dev/null; then
    echo "$PORT is busy: close the terminal that has it open (screen: Ctrl+A, K, Y) and retry" >&2
    exit 1
  fi
  i=0; while [ $i -lt 50 ] && ! dfu_present; do sleep 0.1; i=$((i + 1)); done
fi

# STM32_Programmer_CLI sometimes hangs after a successful DFU start (the device has already left
# DFU mode). Run it in the background and stop it 5 s after it reports the start.
dfu_flash() {
  LOG=$(mktemp)
  STM32_Programmer_CLI -c port=USB1 -w "$ELF" -v -s 0x08000000 > "$LOG" 2>&1 &
  PID=$!
  started=0
  while kill -0 $PID 2>/dev/null; do
    if grep -q "Start operation achieved" "$LOG"; then
      started=$((started + 1))
      [ $started -gt 50 ] && kill $PID 2>/dev/null && break
    fi
    sleep 0.1
  done
  wait $PID 2>/dev/null
  cat "$LOG"
  grep -q "Start operation achieved" "$LOG"; ok=$?
  rm -f "$LOG"
  return $ok
}

if dfu_present; then
  echo "== flashing over USB (DFU)"
  dfu_flash
else
  echo "== flashing over SWD (ST-LINK)"
  STM32_Programmer_CLI -c port=SWD -w "$ELF" -v -rst ||
    STM32_Programmer_CLI -c port=SWD mode=UR -w "$ELF" -v -rst
fi
