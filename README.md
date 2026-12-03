# stm32f4-bare-metal

> **Status: in progress** (topic `in-progress`, removed when the first release is out)

Register-level examples for the STM32F401 **Black Pill**, no HAL, no CubeMX, no USB stack.
Everything runs on the board alone: the output goes to the board's own USB-C port, which the
code turns into a serial port. No USB-serial adapter, no extra parts.

Each example is a folder in `examples/`, built in CI with `arm-none-eabi-gcc`, tested on real
hardware, and linked to the article on [Embedded Notes](https://blog.carrese.eu) that explains it.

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

Shared code in `common/`: [`clock.c`](common/src/clock.c), [`board.c`](common/src/board.c)
(SysTick, LED, button, reboot to bootloader), [`usb_cdc.c`](common/src/usb_cdc.c),
[`console.c`](common/src/console.c) (printf and command lines over USB).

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
- **07-adc-internal**: VDDA 3.283 V (not 3.3), chip at about 30 C.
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
