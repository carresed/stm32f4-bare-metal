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

Shared code in `common/`: [`clock.c`](common/src/clock.c), [`board.c`](common/src/board.c)
(SysTick, LED, button, reboot to bootloader), [`usb_cdc.c`](common/src/usb_cdc.c).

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

## Board

WeAct Black Pill STM32F401CC (works on the F401CE too): 25 MHz crystal, LED on PC13 (active low),
KEY button on PA0, USB on PA11/PA12, SWD on the 4-pin header.

---

MIT · Davide Carrese · [carrese.eu](https://carrese.eu)
