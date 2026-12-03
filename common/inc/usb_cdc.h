/*
 * USB CDC-ACM device (virtual serial port) on the STM32F401 OTG FS, registers only.
 * PA11 = D-, PA12 = D+ (the USB-C connector of the Black Pill). Needs the 48 MHz PLL clock
 * from clock_init().
 *
 * The host sees /dev/tty.usbmodem* (macOS), /dev/ttyACM* (Linux) or COMx (Windows).
 * Baud rate and the other line settings are accepted and ignored: data moves at USB speed.
 */
#ifndef USB_CDC_H
#define USB_CDC_H

#include <stdint.h>

void usb_cdc_init(void);

/* 1 after the host has configured the device (enumeration done). */
int usb_cdc_configured(void);

/* 1 while a terminal has the port open (DTR set by the host). */
int usb_cdc_dtr(void);

/* Non-blocking: return the number of bytes copied/queued (can be less than len). */
int usb_cdc_read(void *buf, int len);
int usb_cdc_write(const void *buf, int len);

/* Bytes received and not read yet. */
int usb_cdc_available(void);

/* Line coding last sent by the host (baud rate in bits/s), for display only. */
uint32_t usb_cdc_baud(void);

/* Counters for debugging with GDB or a console command. */
struct usb_cdc_stats {
    uint32_t resets;       /* USB bus resets */
    uint32_t setups;       /* control requests */
    uint32_t stalls;       /* requests answered with STALL (not supported) */
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t rx_overflow;  /* bytes lost because the RX buffer was full (should stay 0) */
};
extern struct usb_cdc_stats usb_cdc_stats;

#endif
