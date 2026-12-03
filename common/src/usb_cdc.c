/*
 * USB CDC-ACM device on the STM32F401 OTG FS core (Synopsys DWC2), registers only, no HAL,
 * no USB stack. Interrupt driven; the application talks to it through two ring buffers.
 *
 * Endpoints
 *   EP0       control, 64 bytes
 *   EP1 OUT   bulk, 64 bytes, host -> device data
 *   EP1 IN    bulk, 64 bytes, device -> host data
 *   EP2 IN    interrupt, 8 bytes, CDC notifications (declared, never used)
 *
 * FIFO RAM (320 words on the F401): RX 128 words, EP0 TX 16, EP1 TX 64, EP2 TX 16.
 *
 * Flow control: EP1 OUT is re-armed only when the RX ring has room for a full packet, otherwise
 * the core NAKs and the host waits. Nothing is ever dropped.
 *
 * 1200 baud touch: when the host sets 1200 baud, the board reboots into the ST USB bootloader
 * once the request is acknowledged. It runs in the interrupt, so it works even when the
 * application is stuck in a loop.
 *
 * Reference: RM0368 chapter 22 (OTG_FS), USB 2.0 chapter 9, CDC 1.2 / PSTN 1.2.
 */
#include <string.h>
#include "stm32f4xx.h"
#include "usb_cdc.h"
#include "board.h"

/* ---------- registers ---------- */

#define USB_G    ((USB_OTG_GlobalTypeDef *)USB_OTG_FS_PERIPH_BASE)
#define USB_D    ((USB_OTG_DeviceTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_DEVICE_BASE))
#define USB_IN(n)  ((USB_OTG_INEndpointTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_IN_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define USB_OUT(n) ((USB_OTG_OUTEndpointTypeDef *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_OUT_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define USB_FIFO(n) (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_FIFO_BASE + (n) * USB_OTG_FIFO_SIZE))
#define USB_PCGCCTL (*(__IO uint32_t *)(USB_OTG_FS_PERIPH_BASE + USB_OTG_PCGCCTL_BASE))

#define EP0_SIZE   64u
#define DATA_SIZE  64u
#define NOTIF_SIZE 8u

/* GRXSTSP packet status */
#define PKT_OUT_DATA   2u
#define PKT_SETUP_DATA 6u

/* ---------- descriptors ---------- */

#define USB_VID 0x0483u  /* STMicroelectronics */
#define USB_PID 0x5740u  /* ST virtual COM port: macOS, Linux and Windows 10+ need no driver */

static const uint8_t device_desc[18] = {
    18, 1,                      /* bLength, DEVICE */
    0x00, 0x02,                 /* USB 2.0 */
    0x02, 0x00, 0x00,           /* class CDC (communications), declared at device level */
    EP0_SIZE,
    USB_VID & 0xFF, USB_VID >> 8,
    USB_PID & 0xFF, USB_PID >> 8,
    0x00, 0x01,                 /* bcdDevice 1.00 */
    1, 2, 3,                    /* manufacturer, product, serial number strings */
    1,                          /* one configuration */
};

static const uint8_t config_desc[67] = {
    9, 2, 67, 0, 2, 1, 0, 0x80, 50,      /* CONFIGURATION: 67 bytes, 2 interfaces, bus powered, 100 mA */
    /* interface 0: communication class, abstract control model */
    9, 4, 0, 0, 1, 0x02, 0x02, 0x01, 0,
    5, 0x24, 0x00, 0x10, 0x01,           /* header functional descriptor, CDC 1.10 */
    5, 0x24, 0x01, 0x00, 1,              /* call management: data on interface 1 */
    4, 0x24, 0x02, 0x02,                 /* ACM: line coding + control line state */
    5, 0x24, 0x06, 0, 1,                 /* union: master 0, slave 1 */
    7, 5, 0x82, 0x03, NOTIF_SIZE, 0, 16, /* EP2 IN interrupt, every 16 ms */
    /* interface 1: data class */
    9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 0,
    7, 5, 0x01, 0x02, DATA_SIZE, 0, 0,   /* EP1 OUT bulk */
    7, 5, 0x81, 0x02, DATA_SIZE, 0, 0,   /* EP1 IN bulk */
};

static const uint8_t lang_desc[4] = { 4, 3, 0x09, 0x04 };  /* English (US) */
static const char *const strings[] = { 0, "carrese.eu", "Black Pill CDC (bare metal)" };

static uint8_t string_buf[2 + 2 * 32];

/* ASCII -> USB string descriptor (UTF-16LE). */
static int make_string(const char *s)
{
    int n = 0;
    while (s[n] && n < 32) {
        string_buf[2 + 2 * n] = (uint8_t)s[n];
        string_buf[3 + 2 * n] = 0;
        n++;
    }
    string_buf[0] = (uint8_t)(2 + 2 * n);
    string_buf[1] = 3;
    return string_buf[0];
}

/* Serial number: the 96-bit unique device ID as 24 hex digits, so two boards get two ports. */
static int make_serial(void)
{
    static const char hex[] = "0123456789ABCDEF";
    const uint32_t *uid = (const uint32_t *)UID_BASE;
    char s[25];
    for (int w = 0; w < 3; w++)
        for (int i = 0; i < 8; i++)
            s[w * 8 + i] = hex[(uid[w] >> (28 - 4 * i)) & 0xF];
    s[24] = 0;
    return make_string(s);
}

/* ---------- ring buffers ---------- */

#define RX_SIZE 512u   /* powers of two */
#define TX_SIZE 1024u

static uint8_t rx_buf[RX_SIZE], tx_buf[TX_SIZE];
static volatile uint32_t rx_head, rx_tail, tx_head, tx_tail;  /* free-running indexes */

/* ---------- state ---------- */

struct usb_cdc_stats usb_cdc_stats;

static volatile uint8_t configured, dtr, rx_paused, tx_busy;
static uint8_t tx_last_len;
static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0x00, 0, 0, 8 };  /* 115200 8N1 */

static uint8_t setup[8];
static uint8_t ep0_rx[EP0_SIZE];
static uint8_t ep0_rx_len;
static uint8_t ep0_out_request;      /* class request waiting for its data stage, 0 = none */
static uint8_t reboot_pending;       /* 1200 baud seen: reboot after the status stage */

static const uint8_t *ep0_ptr;      /* IN data stage in progress */
static uint16_t ep0_left;
static uint8_t ep0_zlp;
static uint8_t ep0_small[8];        /* replies built on the fly (status, configuration) */

/* ---------- FIFO access ---------- */

static void fifo_write(int ep, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4) {
        uint32_t w = 0, k = n - i < 4 ? n - i : 4;
        memcpy(&w, p + i, k);
        USB_FIFO(ep) = w;
    }
}

static void fifo_read(uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4) {
        uint32_t w = USB_FIFO(0);  /* every OUT endpoint shares the single RX FIFO */
        uint32_t k = n - i < 4 ? n - i : 4;
        if (p)
            memcpy(p + i, &w, k);
    }
}

static void fifo_flush_all(void)
{
    USB_G->GRSTCTL = USB_OTG_GRSTCTL_TXFFLSH | (0x10u << USB_OTG_GRSTCTL_TXFNUM_Pos);
    while (USB_G->GRSTCTL & USB_OTG_GRSTCTL_TXFFLSH) {
    }
    USB_G->GRSTCTL = USB_OTG_GRSTCTL_RXFFLSH;
    while (USB_G->GRSTCTL & USB_OTG_GRSTCTL_RXFFLSH) {
    }
}

/* ---------- endpoint 0 ---------- */

static void ep0_out_arm(void)
{
    USB_OUT(0)->DOEPTSIZ = (3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos) | (1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | EP0_SIZE;
    USB_OUT(0)->DOEPCTL |= USB_OTG_DOEPCTL_EPENA | USB_OTG_DOEPCTL_CNAK;
}

static void ep0_in_next(void)
{
    uint32_t n = ep0_left > EP0_SIZE ? EP0_SIZE : ep0_left;
    USB_IN(0)->DIEPTSIZ = (1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos) | n;
    USB_IN(0)->DIEPCTL |= USB_OTG_DIEPCTL_EPENA | USB_OTG_DIEPCTL_CNAK;
    fifo_write(0, ep0_ptr, n);
    ep0_ptr += n;
    ep0_left -= n;
}

/* IN data stage (or a zero-length status stage when len == 0). */
static void ep0_send(const uint8_t *data, uint16_t len, uint16_t requested)
{
    if (len > requested)
        len = requested;
    ep0_ptr = data;
    ep0_left = len;
    /* A short reply ends with a short packet: if it is a multiple of 64, add a zero-length one. */
    ep0_zlp = len < requested && len > 0 && len % EP0_SIZE == 0;
    ep0_in_next();
    ep0_out_arm();  /* for the host's status stage, and the next SETUP */
}

static void ep0_status(void)
{
    ep0_send(0, 0, 0);
}

static void ep0_stall(void)
{
    USB_IN(0)->DIEPCTL |= USB_OTG_DIEPCTL_STALL;
    USB_OUT(0)->DOEPCTL |= USB_OTG_DOEPCTL_STALL;  /* both cleared by the core on the next SETUP */
    usb_cdc_stats.stalls++;
}

/* ---------- data endpoints ---------- */

static void ep1_out_arm(void)
{
    USB_OUT(1)->DOEPTSIZ = (1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos) | DATA_SIZE;
    USB_OUT(1)->DOEPCTL |= USB_OTG_DOEPCTL_EPENA | USB_OTG_DOEPCTL_CNAK;
}

/* Send the next packet from the TX ring. Called with the USB interrupt masked or from it. */
static void tx_kick(void)
{
    if (tx_busy || !configured)
        return;
    uint32_t n = tx_head - tx_tail;
    if (n == 0) {
        if (tx_last_len == DATA_SIZE) {
            /* The last packet was full: end the transfer with a zero-length packet, or the host
             * keeps waiting for more data. */
            tx_last_len = 0;
            tx_busy = 1;
            USB_IN(1)->DIEPTSIZ = 1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos;
            USB_IN(1)->DIEPCTL |= USB_OTG_DIEPCTL_EPENA | USB_OTG_DIEPCTL_CNAK;
        }
        return;
    }
    if (n > DATA_SIZE)
        n = DATA_SIZE;
    uint8_t pkt[DATA_SIZE];
    for (uint32_t i = 0; i < n; i++)
        pkt[i] = tx_buf[(tx_tail + i) & (TX_SIZE - 1)];
    tx_tail += n;
    tx_last_len = (uint8_t)n;
    tx_busy = 1;
    USB_IN(1)->DIEPTSIZ = (1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos) | n;
    USB_IN(1)->DIEPCTL |= USB_OTG_DIEPCTL_EPENA | USB_OTG_DIEPCTL_CNAK;
    fifo_write(1, pkt, n);
    usb_cdc_stats.tx_bytes += n;
}

static void configure_endpoints(void)
{
    USB_OUT(1)->DOEPCTL = USB_OTG_DOEPCTL_USBAEP | (2u << USB_OTG_DOEPCTL_EPTYP_Pos)
                        | USB_OTG_DOEPCTL_SD0PID_SEVNFRM | DATA_SIZE;
    USB_IN(1)->DIEPCTL = USB_OTG_DIEPCTL_USBAEP | (2u << USB_OTG_DIEPCTL_EPTYP_Pos)
                       | (1u << USB_OTG_DIEPCTL_TXFNUM_Pos) | USB_OTG_DIEPCTL_SD0PID_SEVNFRM
                       | USB_OTG_DIEPCTL_SNAK | DATA_SIZE;
    USB_IN(2)->DIEPCTL = USB_OTG_DIEPCTL_USBAEP | (3u << USB_OTG_DIEPCTL_EPTYP_Pos)
                       | (2u << USB_OTG_DIEPCTL_TXFNUM_Pos) | USB_OTG_DIEPCTL_SD0PID_SEVNFRM
                       | USB_OTG_DIEPCTL_SNAK | NOTIF_SIZE;
    USB_D->DAINTMSK |= (1u << 1) | (1u << (16 + 1));  /* EP1 IN, EP1 OUT */
    rx_head = rx_tail = tx_head = tx_tail = 0;
    tx_busy = 0;
    tx_last_len = 0;
    rx_paused = 0;
    ep1_out_arm();
}

/* ---------- control requests ---------- */

static void handle_setup(void)
{
    uint8_t type = setup[0], req = setup[1];
    uint16_t value = (uint16_t)(setup[2] | setup[3] << 8);
    uint16_t length = (uint16_t)(setup[6] | setup[7] << 8);
    usb_cdc_stats.setups++;
    ep0_out_request = 0;

    if ((type & 0x60) == 0x00) {          /* standard */
        switch (req) {
        case 6: {                         /* GET_DESCRIPTOR */
            uint8_t dtype = value >> 8, index = value & 0xFF;
            if (dtype == 1)
                ep0_send(device_desc, sizeof device_desc, length);
            else if (dtype == 2)
                ep0_send(config_desc, sizeof config_desc, length);
            else if (dtype == 3 && index == 0)
                ep0_send(lang_desc, sizeof lang_desc, length);
            else if (dtype == 3 && index == 3)
                ep0_send(string_buf, (uint16_t)make_serial(), length);
            else if (dtype == 3 && index < sizeof strings / sizeof strings[0])
                ep0_send(string_buf, (uint16_t)make_string(strings[index]), length);
            else
                ep0_stall();              /* device qualifier etc.: we are full speed only */
            return;
        }
        case 5:                           /* SET_ADDRESS: the DWC2 core wants it before the status stage */
            USB_D->DCFG = (USB_D->DCFG & ~USB_OTG_DCFG_DAD) | ((value & 0x7Fu) << USB_OTG_DCFG_DAD_Pos);
            ep0_status();
            return;
        case 9:                           /* SET_CONFIGURATION */
            if (value == 1) {
                configure_endpoints();
                configured = 1;
            } else {
                configured = 0;
                dtr = 0;
            }
            ep0_status();
            return;
        case 8:                           /* GET_CONFIGURATION */
            ep0_small[0] = configured;
            ep0_send(ep0_small, 1, length);
            return;
        case 0:                           /* GET_STATUS: not self powered, no remote wakeup, not halted */
            ep0_small[0] = ep0_small[1] = 0;
            ep0_send(ep0_small, 2, length);
            return;
        case 1:                           /* CLEAR_FEATURE */
        case 3:                           /* SET_FEATURE */
        case 11:                          /* SET_INTERFACE (only alternate setting 0) */
            ep0_status();
            return;
        case 10:                          /* GET_INTERFACE */
            ep0_small[0] = 0;
            ep0_send(ep0_small, 1, length);
            return;
        }
    } else if ((type & 0x60) == 0x20) {   /* class (CDC) */
        switch (req) {
        case 0x20:                        /* SET_LINE_CODING: 7 bytes follow in the data stage */
            ep0_out_request = req;
            ep0_rx_len = 0;
            ep0_out_arm();
            return;
        case 0x21:                        /* GET_LINE_CODING */
            ep0_send(line_coding, sizeof line_coding, length);
            return;
        case 0x22:                        /* SET_CONTROL_LINE_STATE: bit 0 = DTR (terminal open) */
            dtr = value & 1;
            ep0_status();
            return;
        case 0x23:                        /* SEND_BREAK */
            ep0_status();
            return;
        }
    }
    ep0_stall();
}

/* EP0 OUT transfer complete: the data stage of SET_LINE_CODING, or a status stage (ignored). */
static void ep0_out_done(void)
{
    if (ep0_out_request == 0x20) {
        if (ep0_rx_len >= sizeof line_coding)
            memcpy(line_coding, ep0_rx, sizeof line_coding);
        if (usb_cdc_baud() == 1200)
            reboot_pending = 1;
        ep0_out_request = 0;
        ep0_status();
    }
}

/* ---------- bus events ---------- */

static void bus_reset(void)
{
    usb_cdc_stats.resets++;
    configured = 0;
    dtr = 0;
    USB_D->DCTL &= ~USB_OTG_DCTL_RWUSIG;
    fifo_flush_all();
    for (int i = 0; i < 4; i++) {
        USB_IN(i)->DIEPINT = 0xFFFFu;
        USB_OUT(i)->DOEPINT = 0xFFFFu;
        USB_OUT(i)->DOEPCTL |= USB_OTG_DOEPCTL_SNAK;
    }
    USB_D->DAINTMSK = (1u << 0) | (1u << 16);  /* EP0 IN and OUT */
    USB_D->DOEPMSK = USB_OTG_DOEPMSK_STUPM | USB_OTG_DOEPMSK_XFRCM;
    USB_D->DIEPMSK = USB_OTG_DIEPMSK_XFRCM | USB_OTG_DIEPMSK_TOM;
    USB_D->DCFG &= ~USB_OTG_DCFG_DAD;
    ep0_out_arm();
}

static void enum_done(void)
{
    USB_IN(0)->DIEPCTL &= ~USB_OTG_DIEPCTL_MPSIZ;  /* 0 = 64 bytes for EP0 */
    USB_D->DCTL |= USB_OTG_DCTL_CGINAK;
}

static void rx_fifo_level(void)
{
    uint32_t st = USB_G->GRXSTSP;
    uint32_t ep = st & USB_OTG_GRXSTSP_EPNUM;
    uint32_t n = (st & USB_OTG_GRXSTSP_BCNT) >> USB_OTG_GRXSTSP_BCNT_Pos;
    uint32_t pkt = (st & USB_OTG_GRXSTSP_PKTSTS) >> USB_OTG_GRXSTSP_PKTSTS_Pos;

    if (pkt == PKT_SETUP_DATA) {
        fifo_read(setup, 8);
    } else if (pkt == PKT_OUT_DATA && n) {
        if (ep == 0) {
            uint32_t k = n > EP0_SIZE ? EP0_SIZE : n;
            fifo_read(ep0_rx, k);
            ep0_rx_len = (uint8_t)k;
        } else if (ep == 1) {
            uint8_t pkt_buf[DATA_SIZE];
            fifo_read(pkt_buf, n);
            for (uint32_t i = 0; i < n; i++) {
                if (rx_head - rx_tail < RX_SIZE)
                    rx_buf[rx_head++ & (RX_SIZE - 1)] = pkt_buf[i];
                else
                    usb_cdc_stats.rx_overflow++;
            }
            usb_cdc_stats.rx_bytes += n;
        } else {
            fifo_read(0, n);
        }
    }
    /* other statuses (transfer/setup completed, global NAK) carry no data */
}

static void out_endpoints(void)
{
    uint32_t daint = USB_D->DAINT & USB_D->DAINTMSK;
    if (daint & (1u << 16)) {
        uint32_t f = USB_OUT(0)->DOEPINT;
        USB_OUT(0)->DOEPINT = f;
        if (f & USB_OTG_DOEPINT_XFRC)
            ep0_out_done();
        if (f & USB_OTG_DOEPINT_STUP)
            handle_setup();
    }
    if (daint & (1u << 17)) {
        uint32_t f = USB_OUT(1)->DOEPINT;
        USB_OUT(1)->DOEPINT = f;
        if (f & USB_OTG_DOEPINT_XFRC) {
            if (RX_SIZE - (rx_head - rx_tail) >= DATA_SIZE)
                ep1_out_arm();
            else
                rx_paused = 1;  /* usb_cdc_read() re-arms when there is room */
        }
    }
}

static void in_endpoints(void)
{
    uint32_t daint = USB_D->DAINT & USB_D->DAINTMSK;
    if (daint & (1u << 0)) {
        uint32_t f = USB_IN(0)->DIEPINT;
        USB_IN(0)->DIEPINT = f;
        if (f & USB_OTG_DIEPINT_XFRC) {
            if (ep0_left) {
                ep0_in_next();
            } else if (ep0_zlp) {
                ep0_zlp = 0;
                ep0_in_next();  /* ep0_left is 0: zero-length packet */
            } else if (reboot_pending) {
                reboot_to_bootloader();  /* the host has the status stage: safe to go */
            }
        }
    }
    if (daint & (1u << 1)) {
        uint32_t f = USB_IN(1)->DIEPINT;
        USB_IN(1)->DIEPINT = f;
        if (f & USB_OTG_DIEPINT_XFRC) {
            tx_busy = 0;
            tx_kick();
        }
    }
}

void OTG_FS_IRQHandler(void)
{
    uint32_t s = USB_G->GINTSTS & USB_G->GINTMSK;

    if (s & USB_OTG_GINTSTS_USBRST) {
        USB_G->GINTSTS = USB_OTG_GINTSTS_USBRST;
        bus_reset();
    }
    if (s & USB_OTG_GINTSTS_ENUMDNE) {
        USB_G->GINTSTS = USB_OTG_GINTSTS_ENUMDNE;
        enum_done();
    }
    while (USB_G->GINTSTS & USB_OTG_GINTSTS_RXFLVL)
        rx_fifo_level();
    if (s & USB_OTG_GINTSTS_OEPINT)
        out_endpoints();
    if (s & USB_OTG_GINTSTS_IEPINT)
        in_endpoints();
    if (s & USB_OTG_GINTSTS_USBSUSP) {
        USB_G->GINTSTS = USB_OTG_GINTSTS_USBSUSP;
        dtr = 0;  /* cable pulled or host asleep */
    }
    if (s & USB_OTG_GINTSTS_WKUINT)
        USB_G->GINTSTS = USB_OTG_GINTSTS_WKUINT;
}

/* ---------- init ---------- */

static void spin(uint32_t n)
{
    while (n--)
        __NOP();
}

void usb_cdc_init(void)
{
    /* PA11 (D-), PA12 (D+): alternate function 10, very high speed */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    (void)RCC->AHB1ENR;
    GPIOA->OSPEEDR |= (3u << (11 * 2)) | (3u << (12 * 2));
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~((0xFu << ((11 - 8) * 4)) | (0xFu << ((12 - 8) * 4))))
                  | (10u << ((11 - 8) * 4)) | (10u << ((12 - 8) * 4));
    GPIOA->MODER = (GPIOA->MODER & ~((3u << (11 * 2)) | (3u << (12 * 2))))
                 | (2u << (11 * 2)) | (2u << (12 * 2));

    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;

    /* Core soft reset */
    while (!(USB_G->GRSTCTL & USB_OTG_GRSTCTL_AHBIDL)) {
    }
    USB_G->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
    while (USB_G->GRSTCTL & USB_OTG_GRSTCTL_CSRST) {
    }
    spin(1000);

    /* Stay disconnected while setting up, long enough for the host to notice a re-flash. */
    USB_D->DCTL |= USB_OTG_DCTL_SDIS;

    /* Device mode, turnaround time 6 for AHB >= 32 MHz. Forcing the mode takes up to 25 ms. */
    USB_G->GUSBCFG = (USB_G->GUSBCFG & ~(USB_OTG_GUSBCFG_TRDT | USB_OTG_GUSBCFG_FHMOD))
                   | USB_OTG_GUSBCFG_FDMOD | (6u << USB_OTG_GUSBCFG_TRDT_Pos);
    spin(SystemCoreClock / 40);  /* > 25 ms */

    /* PHY on. The Black Pill does not wire VBUS to PA9, so VBUS sensing must be off. */
    USB_G->GCCFG = USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS;
    USB_PCGCCTL = 0;

    USB_D->DCFG = (USB_D->DCFG & ~(USB_OTG_DCFG_DSPD | USB_OTG_DCFG_DAD)) | (3u << USB_OTG_DCFG_DSPD_Pos); /* full speed */

    /* FIFOs, in 32-bit words: RX, then each TX FIFO as (depth << 16) | start */
    USB_G->GRXFSIZ = 128;
    USB_G->DIEPTXF0_HNPTXFSIZ = (16u << 16) | 128u;
    USB_G->DIEPTXF[0] = (64u << 16) | 144u;   /* EP1 IN */
    USB_G->DIEPTXF[1] = (16u << 16) | 208u;   /* EP2 IN */
    fifo_flush_all();

    USB_D->DIEPMSK = 0;
    USB_D->DOEPMSK = 0;
    USB_D->DAINTMSK = 0;
    USB_G->GINTSTS = 0xFFFFFFFFu;
    USB_G->GINTMSK = USB_OTG_GINTMSK_USBRST | USB_OTG_GINTMSK_ENUMDNEM | USB_OTG_GINTMSK_RXFLVLM
                   | USB_OTG_GINTMSK_IEPINT | USB_OTG_GINTMSK_OEPINT | USB_OTG_GINTMSK_USBSUSPM
                   | USB_OTG_GINTMSK_WUIM;
    USB_G->GAHBCFG |= USB_OTG_GAHBCFG_GINT;

    NVIC_SetPriority(OTG_FS_IRQn, 6);
    NVIC_EnableIRQ(OTG_FS_IRQn);

    spin(SystemCoreClock / 40);
    USB_D->DCTL &= ~USB_OTG_DCTL_SDIS;   /* connect: pull-up on D+ */
}

/* ---------- application API ---------- */

int usb_cdc_configured(void) { return configured; }
int usb_cdc_dtr(void) { return configured && dtr; }
int usb_cdc_available(void) { return (int)(rx_head - rx_tail); }

uint32_t usb_cdc_baud(void)
{
    return (uint32_t)line_coding[0] | (uint32_t)line_coding[1] << 8
         | (uint32_t)line_coding[2] << 16 | (uint32_t)line_coding[3] << 24;
}

int usb_cdc_read(void *buf, int len)
{
    /* Copy first, publish the new tail after: the interrupt must never see a slot as free
     * before it has been read. */
    uint8_t *p = buf;
    uint32_t tail = rx_tail, head = rx_head;
    int n = 0;
    while (n < len && tail != head)
        p[n++] = rx_buf[tail++ & (RX_SIZE - 1)];
    __DMB();
    rx_tail = tail;

    if (rx_paused && RX_SIZE - (rx_head - rx_tail) >= DATA_SIZE) {
        NVIC_DisableIRQ(OTG_FS_IRQn);
        if (rx_paused && configured) {
            rx_paused = 0;
            ep1_out_arm();
        }
        NVIC_EnableIRQ(OTG_FS_IRQn);
    }
    return n;
}

int usb_cdc_write(const void *buf, int len)
{
    if (!configured)
        return 0;
    /* Store the bytes first, publish the new head after: if the head moved first, an interrupt
     * landing in between would send a slot that still holds old data. */
    const uint8_t *p = buf;
    uint32_t head = tx_head, tail = tx_tail;
    int n = 0;
    while (n < len && head - tail < TX_SIZE)
        tx_buf[head++ & (TX_SIZE - 1)] = p[n++];
    __DMB();
    tx_head = head;

    NVIC_DisableIRQ(OTG_FS_IRQn);
    tx_kick();
    NVIC_EnableIRQ(OTG_FS_IRQn);
    return n;
}
