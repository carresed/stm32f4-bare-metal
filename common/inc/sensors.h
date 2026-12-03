/* VDDA and chip temperature from VREFINT and the temperature sensor. From 07-adc-internal. */
#ifndef SENSORS_H
#define SENSORS_H

#include <stdint.h>

void sensors_init(void);  /* ADC1 scan + DMA2 stream 0 circular, runs forever */
void sensors_read(uint32_t *vdda_mv, int32_t *temp_c100);  /* average of the last 64 samples */

#endif
