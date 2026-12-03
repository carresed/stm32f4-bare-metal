/*
 * 05-flash-persistent: data that survives resets, re-flashing and power cycles, in internal flash.
 *
 * Flash is erased a whole sector at a time (here 128 KB, about 1 s) and a bit can only go from
 * 1 to 0, so values are not overwritten: every change appends a 16-byte record to sector 5, and
 * the newest valid record wins. The sector is erased only when it is full (8192 records).
 * Each record carries a CRC-32 from the hardware CRC unit: a write cut by a reset or a power
 * loss leaves a record with a wrong CRC, which is skipped.
 *
 *     ./flash.sh flash-persistent
 *     screen /dev/cu.usbmodem101 115200
 * Commands: status, set <n>, history, tear, erase, reboot. Unplug the cable: it is all still there.
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-02-stm32-flash-memory-write-erase-persistent-data/
 *       https://blog.carrese.eu/articles/2026-07-06-stm32-crc-peripheral-hardware-checksum/
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32f4xx.h"
#include "board.h"
#include "console.h"

#define SECTOR      5u
#define KEY1        0x45670123u
#define KEY2        0xCDEF89ABu

struct record {
    uint32_t seq;     /* write number, never reused: the highest valid one is the current state */
    uint32_t boots;
    uint32_t value;   /* set by the user */
    uint32_t crc;     /* CRC-32 of the 3 words above */
};

extern const struct record _data_flash_start[], _data_flash_end[];  /* from the linker script */
#define FIRST _data_flash_start
#define SLOTS ((uint32_t)(_data_flash_end - _data_flash_start))

/* ---------- CRC unit: CRC-32 (poly 0x04C11DB7), 32-bit words, no reflection ---------- */

/* Feed the fields one by one. Passing &r->seq as an array of 3 words looks equivalent, but
 * reading past a struct member is undefined behaviour: with -O2 GCC computed the CRC before
 * storing boots and value, and every new record was invalid. */
static uint32_t record_crc(const struct record *r)
{
    CRC->CR = CRC_CR_RESET;
    CRC->DR = r->seq;
    CRC->DR = r->boots;
    CRC->DR = r->value;
    return CRC->DR;
}

static int record_valid(const struct record *r)
{
    return record_crc(r) == r->crc;
}

static int record_empty(const struct record *r)
{
    return r->seq == 0xFFFFFFFFu && r->boots == 0xFFFFFFFFu && r->value == 0xFFFFFFFFu && r->crc == 0xFFFFFFFFu;
}

/* ---------- flash programming ---------- */

static void flash_unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = KEY1;
        FLASH->KEYR = KEY2;
    }
}

static uint32_t flash_wait(void)
{
    while (FLASH->SR & FLASH_SR_BSY) {
    }
    uint32_t err = FLASH->SR & (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR);
    FLASH->SR = err | FLASH_SR_EOP;  /* write 1 to clear */
    return err;
}

/* The data cache may still hold what was there before: flush it after every change. */
static void flash_cache_reset(void)
{
    FLASH->ACR &= ~FLASH_ACR_DCEN;
    FLASH->ACR |= FLASH_ACR_DCRST;
    FLASH->ACR &= ~FLASH_ACR_DCRST;
    FLASH->ACR |= FLASH_ACR_DCEN;
}

static uint32_t sector_erase(void)
{
    flash_unlock();
    flash_wait();
    /* x32 parallelism (needs 2.7-3.6 V). The CPU stalls on flash reads until the erase ends. */
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_SER | (SECTOR << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    uint32_t err = flash_wait();
    FLASH->CR = FLASH_CR_LOCK;
    flash_cache_reset();
    return err;
}

static uint32_t program_words(volatile uint32_t *dst, const uint32_t *src, int n)
{
    flash_unlock();
    flash_wait();
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG;
    uint32_t err = 0;
    for (int i = 0; i < n && !err; i++) {
        dst[i] = src[i];
        err = flash_wait();
    }
    FLASH->CR = FLASH_CR_LOCK;
    flash_cache_reset();
    return err;
}

/* ---------- the log ---------- */

static const struct record *latest(void)
{
    const struct record *best = 0;
    for (uint32_t i = 0; i < SLOTS && !record_empty(&FIRST[i]); i++)
        if (record_valid(&FIRST[i]) && (!best || FIRST[i].seq > best->seq))
            best = &FIRST[i];
    return best;
}

static uint32_t used_slots(void)
{
    uint32_t i = 0;
    while (i < SLOTS && !record_empty(&FIRST[i]))
        i++;
    return i;
}

/* Append a record; erase first if the sector is full. words = 4 normally, 3 to simulate a torn write. */
static uint32_t append(uint32_t boots, uint32_t value, int words)
{
    const struct record *last = latest();
    struct record r = { last ? last->seq + 1 : 1, boots, value, 0 };
    r.crc = record_crc(&r);

    uint32_t slot = used_slots();
    if (slot == SLOTS) {
        printf("sector full: erasing (about 1 s)\r\n");
        uint32_t err = sector_erase();
        if (err)
            return err;
        slot = 0;
    }
    const uint32_t w[4] = { r.seq, r.boots, r.value, r.crc };
    return program_words((volatile uint32_t *)&FIRST[slot], w, words);
}

/* ---------- console ---------- */

static uint32_t boots, value;

static void status(void)
{
    const struct record *r = latest();
    uint32_t used = used_slots();
    printf("boots %lu   value %lu   record #%lu at 0x%08lX\r\n", (unsigned long)boots, (unsigned long)value,
           r ? (unsigned long)r->seq : 0ul, (unsigned long)(uintptr_t)r);
    printf("sector 5: %lu of %lu slots used (%lu%%), erase when full\r\n", (unsigned long)used,
           (unsigned long)SLOTS, (unsigned long)(used * 100u / SLOTS));
}

static void history(void)
{
    uint32_t used = used_slots();
    uint32_t from = used > 10 ? used - 10 : 0;
    for (uint32_t i = from; i < used; i++) {
        const struct record *r = &FIRST[i];
        printf("0x%08lX  #%-5lu boots %-4lu value %-10lu crc %08lX %s\r\n", (unsigned long)(uintptr_t)r,
               (unsigned long)r->seq, (unsigned long)r->boots, (unsigned long)r->value,
               (unsigned long)r->crc, record_valid(r) ? "ok" : "BAD CRC: skipped");
    }
}

static void check(uint32_t err)
{
    if (err)
        printf("flash error, FLASH->SR = 0x%02lX\r\n", (unsigned long)err);
}

#define HELP "commands: status, set <n>, history, tear, erase, reboot\r\n"

int main(void)
{
    board_init();
    RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN;
    (void)RCC->AHB1ENR;

    /* Count this boot: one record per boot */
    const struct record *r = latest();
    boots = (r ? r->boots : 0) + 1;
    value = r ? r->value : 0;
    uint32_t boot_err = append(boots, value, 4);

    console_init();
    char line[32];

    for (;;) {
        if (console_opened()) {
            printf("\r\nstm32f4-bare-metal / 05-flash-persistent\r\n");
            check(boot_err);
            status();
            printf(HELP "> ");
        }
        int n = console_readline(line, sizeof line);
        if (n < 0)
            continue;
        if (!strcmp(line, "status")) {
            status();
        } else if (!strncmp(line, "set ", 4)) {
            value = (uint32_t)strtoul(line + 4, 0, 0);
            check(append(boots, value, 4));
            printf("value %lu saved\r\n", (unsigned long)value);
        } else if (!strcmp(line, "history")) {
            history();
        } else if (!strcmp(line, "tear")) {
            /* What a reset in the middle of a write leaves behind: data written, CRC not. */
            check(append(boots, 0xDEADu, 3));
            printf("wrote a record without its CRC (value 0xDEAD). It is ignored: see history\r\n");
        } else if (!strcmp(line, "erase")) {
            printf("erasing sector 5 (about 1 s, USB pauses)...\r\n");
            check(sector_erase());
            boots = value = 0;
            printf("empty. boots and value restart from 0\r\n");
        } else if (!strcmp(line, "reboot")) {
            NVIC_SystemReset();
        } else if (n) {
            printf(HELP);
        }
        printf("> ");
    }
}
