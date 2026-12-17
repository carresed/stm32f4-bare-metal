# stm32f4-bare-metal

[![CI](https://github.com/carresed/stm32f4-bare-metal/actions/workflows/ci.yml/badge.svg)](https://github.com/carresed/stm32f4-bare-metal/actions/workflows/ci.yml)

Register-level examples for the STM32F401 **Black Pill**, no HAL, no CubeMX, no USB stack.
Everything runs on the board alone: the output goes to the board's own USB-C port, which the
code turns into a serial port. No USB-serial adapter, no extra parts.

The whole project explained, with what the board measured and how to fork it:
[the write-up on Embedded Notes](https://carrese.eu/blog/articles/2026-12-03-stm32f4-bare-metal-black-pill-usb-cdc/).
Prebuilt binaries to try the system console without a toolchain: [release v1.0](https://github.com/carresed/stm32f4-bare-metal/releases/tag/v1.0).

Each example is a folder in `examples/`, built in CI with `arm-none-eabi-gcc`, tested on real
hardware, and linked to the article on [Embedded Notes](https://carrese.eu/blog/) that explains it.

| Example | What it shows | Status |
|---|---|---|
| [`01-clock-pll`](examples/01-clock-pll) | 16 MHz HSI to 84 MHz from the 25 MHz crystal, 48 MHz for USB, flash wait states, MCO1 | built |
| [`02-usb-cdc`](examples/02-usb-cdc) | USB CDC-ACM device on the OTG FS core: a serial port on the USB-C connector | tested on hardware |
| [`03-exti-button`](examples/03-exti-button) | KEY button on EXTI, both edges, debounce in the main loop, bounces counted | tested on hardware |
| [`04-iwdg`](examples/04-iwdg) | independent watchdog, reset cause from `RCC->CSR`, real timeout measured | tested on hardware |
| [`05-flash-persistent`](examples/05-flash-persistent) | append-only log in flash sector 5, hardware CRC-32, torn writes skipped | tested on hardware |
| [`06-rtc-backup`](examples/06-rtc-backup) | RTC on the 32.768 kHz crystal, alarm, 1 Hz wakeup, backup registers | tested on hardware |
| [`07-adc-internal`](examples/07-adc-internal) | VDDA and chip temperature: ADC scan, circular DMA, factory calibration | tested on hardware |
| [`08-timer-capture`](examples/08-timer-capture) | TIM5 input capture measures LSI and LSE through internal remaps, no wires | tested on hardware |
| [`09-mpu-faults`](examples/09-mpu-faults) | MPU NULL and stack guards, fault handlers, dumps for the fault decoder | tested on hardware |
| [`10-system-console`](examples/10-system-console) | **all of the above in one shell over USB** | tested on hardware |

Examples 01-09 are standalone: each explains one peripheral step by step in its own `main.c`.
The reusable versions live in `common/` and are what `10-system-console` is built from:

| Module | |
|---|---|
| [`clock.c`](common/src/clock.c) | 84 MHz PLL from the 25 MHz crystal, 48 MHz for USB |
| [`board.c`](common/src/board.c) | SysTick, LED, button, reboot into the bootloader |
| [`usb_cdc.c`](common/src/usb_cdc.c) | USB CDC-ACM device on the OTG FS core |
| [`console.c`](common/src/console.c) | printf, line editing, history, messages that do not break the typed line |
| [`rtc.c`](common/src/rtc.c) | RTC on LSE, alarm, backup registers |
| [`sensors.c`](common/src/sensors.c) | VDDA and chip temperature, ADC + DMA |
| [`osc.c`](common/src/osc.c) | LSI/LSE frequency with TIM5 input capture |
| [`flash_log.c`](common/src/flash_log.c) | append-only records in flash sector 5 with CRC |
| [`fault.c`](common/src/fault.c) | MPU guards, fault handlers, crash record for the decoder |

## The system console

```text
$ ./flash.sh system-console
$ screen /dev/cu.usbmodem101 115200

stm32f4-bare-metal system console 1.0 - STM32F401 Black Pill, registers only
boot #3, reset: watchdog
type help

> info
firmware   stm32f4-bare-metal system-console 1.0, built Dec  3 2026 15:47:59
chip       STM32F401, device 0x423 rev 0x0001, 256 KB flash, UID 303937363334510B004D0059
clock      84 MHz from the 25 MHz crystal, APB1 42 MHz, USB 48 MHz
rtc        LSE 32.768 kHz crystal
uptime     0d 00:00:03
reset      watchdog
boots      3 (flash log, 5 of 8192 records used)
watchdog   off
> osc
measuring with TIM5 input capture, 0.5 s each...
LSI 34451.184 Hz (watchdog clock: "1 s" lasts 928 ms)
LSE 32772.560 Hz (+139.16 ppm against the 25 MHz crystal)
> monitor
time, sensors and uptime once a second. Any key stops
2026-12-03 Thu 15:49:44   VDDA 3.224 V   chip 30.60 C   up 0d 00:00:04
[RTC alarm] 2026-12-03 Thu 15:49:45
2026-12-03 Thu 15:49:45   VDDA 3.226 V   chip 30.55 C   up 0d 00:00:05
```

Commands: `help`, `info`, `uptime`, `sensors`, `time [set ...]`, `alarm <s>`, `osc`,
`led on|off|blink`, `key`, `nv [value]`, `wdt [on]`, `hang`, `crash [type|clear]`, `usb`,
`monitor`, `reboot`, `dfu`. Up/down arrows recall commands; KEY presses and alarms show up as
they happen without breaking the line being typed. After a crash, the next boot prints the
dump for [cortex-m-fault-decoder](https://github.com/carresed/cortex-m-fault-decoder).

## Build and flash

Needs `arm-none-eabi-gcc`, `cmake`, `ninja` and STM32CubeProgrammer (`STM32_Programmer_CLI`).
On macOS the copies installed by the VS Code STM32Cube extension are found automatically.

```sh
./build.sh                 # every example, into build/Debug/bin/
./flash.sh usb-cdc         # build, flash, run
```

`flash.sh` picks the way in by itself:

1. **USB, no buttons.** If the board runs an example with USB CDC, the script opens its port at
   1200 baud. The firmware reboots into the ST system bootloader (USB DFU) and the new image goes
   in over the same cable. About 2 seconds.
2. **USB, first time.** Hold **BOOT0**, press and release **NRST**, release BOOT0: the board starts
   in the bootloader and `flash.sh` uses it.
3. **ST-LINK** over SWD (SWDIO, SWCLK, GND), if no USB bootloader shows up.

## The USB serial port

```sh
./flash.sh usb-cdc
ls /dev/cu.usbmodem*                      # Linux: /dev/ttyACM0
screen /dev/cu.usbmodem101 115200         # quit: Ctrl+A, K, Y
```

```text
stm32f4-bare-metal / 02-usb-cdc
STM32F401 at 84 MHz (25 MHz crystal), USB full speed, registers only
type something: it comes back. Ctrl+T = USB counters
```

The baud rate is ignored (it is USB), except 1200, which means "reboot into the bootloader".
macOS, Linux and Windows 10+ use their built-in CDC driver. Tested on macOS: 100 kB echoed back
with no byte lost or changed.

## What the examples measured

On one Black Pill STM32F401CC:

- **03-exti-button**: 24 presses, 26 extra edges from contact bounce, 23 of them on release.
  The worst release gave 11 edges. Presses lasted 85-145 ms, so a 20 ms debounce loses nothing.
- **04-iwdg**: the watchdog fired 929 ms after the last refresh instead of the nominal 1000 ms:
  the LSI runs at about 34 kHz, not 32. Size the timeout for the LSI range (17-47 kHz).
- **08-timer-capture**: LSI 34.47 kHz, which predicts 928 ms for that watchdog: two examples,
  two methods, same number. The LSE runs +136 ppm against the 25 MHz crystal.
- **07-adc-internal**: VDDA 3.283 V, and 3.218 V ten minutes later on the same USB port. That is
  why the temperature is computed from the measured VDDA, not from an assumed 3.3 V.
- **The two crystals**: the RTC on the 32.768 kHz crystal gained 94 ms in 7 minutes against the
  Mac's NTP clock, +224 ppm (19 s a day). With the +136 ppm between LSE and HSE from
  08-timer-capture, the 25 MHz crystal is about +88 ppm. Both are outside the usual +-20 ppm:
  cheap board, load capacitors not matched. Calibrate the RTC (`RTC_CALR`) if time matters.
- **09-mpu-faults**: a 32-byte stack guard did not catch a recursion with 150-byte frames: each
  frame jumped over it, the stack silently overwrote `.bss`. With a 1 KB guard every overflow
  is a MemManage with `MSTKERR`. The dumps decode as "stack overflow during exception entry"
  and "NULL pointer plus offset 0x4" in [cortex-m-fault-decoder](https://github.com/carresed/cortex-m-fault-decoder).
- **05-flash-persistent**: erasing the 128 KB sector stalls the CPU for about 1 s; USB stays up.
- **02-usb-cdc**: 100 kB echoed back with no byte lost or changed.

## Memory map

| | |
|---|---|
| `0x08000000`-`0x0801FFFF` | code, sectors 0-4 |
| `0x08020000`-`0x0803FFFF` | sector 5, data of `05-flash-persistent`, never erased by flashing |
| `0x2000F000`-`0x2000FFFF` | main stack (4 KB); `09-mpu-faults` guards its lowest 1 KB |

## Board

WeAct Black Pill STM32F401CC (works on the F401CE too): 25 MHz crystal, LED on PC13 (active low),
KEY button on PA0, USB on PA11/PA12, SWD on the 4-pin header.

---

MIT · Davide Carrese · [carrese.eu](https://carrese.eu)
