/* Append-only record log in flash sector 5, CRC-32 per record. From 05-flash-persistent. */
#ifndef FLASH_LOG_H
#define FLASH_LOG_H

#include <stdint.h>

struct flash_record {
    uint32_t seq, boots, value, crc;
};

int flash_log_latest(struct flash_record *out);           /* 1 if a valid record exists */
uint32_t flash_log_append(uint32_t boots, uint32_t value); /* 0, or the FLASH->SR error bits */
uint32_t flash_log_erase(void);                            /* ~1 s, the CPU stalls */
uint32_t flash_log_used(void);
uint32_t flash_log_slots(void);

#endif
