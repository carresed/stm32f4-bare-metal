/* See 05-flash-persistent for the step-by-step version. */
#include "stm32f4xx.h"
#include "flash_log.h"

#define SECTOR 5u

extern const struct flash_record _data_flash_start[], _data_flash_end[];
#define FIRST _data_flash_start
#define SLOTS ((uint32_t)(_data_flash_end - _data_flash_start))

/* Field by field, not as an array starting at &r->seq: reading past a member is undefined
 * behaviour, and with -O2 GCC computed the CRC before storing boots and value. */
static uint32_t record_crc(const struct flash_record *r)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN;
    CRC->CR = CRC_CR_RESET;
    CRC->DR = r->seq;
    CRC->DR = r->boots;
    CRC->DR = r->value;
    return CRC->DR;
}

static int valid(const struct flash_record *r) { return record_crc(r) == r->crc; }

static int empty(const struct flash_record *r)
{
    return (r->seq & r->boots & r->value & r->crc) == 0xFFFFFFFFu;
}

static uint32_t wait_done(void)
{
    while (FLASH->SR & FLASH_SR_BSY) {
    }
    uint32_t err = FLASH->SR & (FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR);
    FLASH->SR = err | FLASH_SR_EOP;
    return err;
}

static void unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = 0x45670123u;
        FLASH->KEYR = 0xCDEF89ABu;
    }
    wait_done();
}

static void relock(void)
{
    FLASH->CR = FLASH_CR_LOCK;
    FLASH->ACR &= ~FLASH_ACR_DCEN;  /* drop what the data cache remembers */
    FLASH->ACR |= FLASH_ACR_DCRST;
    FLASH->ACR &= ~FLASH_ACR_DCRST;
    FLASH->ACR |= FLASH_ACR_DCEN;
}

uint32_t flash_log_slots(void) { return SLOTS; }

uint32_t flash_log_used(void)
{
    uint32_t i = 0;
    while (i < SLOTS && !empty(&FIRST[i]))
        i++;
    return i;
}

int flash_log_latest(struct flash_record *out)
{
    const struct flash_record *best = 0;
    for (uint32_t i = 0; i < SLOTS && !empty(&FIRST[i]); i++)
        if (valid(&FIRST[i]) && (!best || FIRST[i].seq > best->seq))
            best = &FIRST[i];
    if (best)
        *out = *best;
    return best != 0;
}

uint32_t flash_log_erase(void)
{
    unlock();
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_SER | (SECTOR << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    uint32_t err = wait_done();
    relock();
    return err;
}

uint32_t flash_log_append(uint32_t boots, uint32_t value)
{
    struct flash_record last, r;
    r.seq = flash_log_latest(&last) ? last.seq + 1 : 1;
    r.boots = boots;
    r.value = value;
    r.crc = record_crc(&r);

    uint32_t slot = flash_log_used();
    if (slot == SLOTS) {
        uint32_t err = flash_log_erase();
        if (err)
            return err;
        slot = 0;
    }
    volatile uint32_t *dst = (volatile uint32_t *)&FIRST[slot];
    const uint32_t src[4] = { r.seq, r.boots, r.value, r.crc };
    unlock();
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG;
    uint32_t err = 0;
    for (int i = 0; i < 4 && !err; i++) {
        dst[i] = src[i];
        err = wait_done();
    }
    relock();
    return err;
}
