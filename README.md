# stm32f4-bare-metal

> **Status: in progress** (topic `in-progress`, removed when the first release is out)

Register-level peripheral examples for the STM32F401, no HAL. One folder per example, each
linked to the article on [Embedded Notes](https://blog.carrese.eu) that explains it, built in CI
with `arm-none-eabi-gcc`, tested on real hardware.

Planned: clock tree and flash latency, USART with interrupt ring buffer, UART RX with DMA and IDLE
line, I2C master with error handling, SPI master with DMA, ADC scan with DMA, timer input
capture, flash write and erase for persistent data.
