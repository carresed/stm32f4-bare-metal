/*
 * 07-adc-internal: chip temperature and supply voltage from the ADC, scan mode + circular DMA.
 *
 * Two internal channels, no pins: VREFINT (channel 17, ~1.21 V) and the temperature sensor
 * (channel 18 on the F401). The ADC scans both forever, DMA2 stream 0 copies every result into
 * a buffer in a circle, and the CPU only averages the buffer once a second.
 *
 * VDDA is not assumed to be 3.3 V: it comes from VREFINT and its factory calibration
 * (VDDA = 3.3 V * VREFINT_CAL / VREFINT). The temperature uses the two factory points
 * TS_CAL1 (30 C) and TS_CAL2 (110 C), rescaled to the real VDDA.
 *
 *     ./flash.sh adc-internal
 *     screen /dev/cu.usbmodem101 115200
 * Prints once a second. Put a finger on the chip and watch it warm up.
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-06-stm32-adc-scan-dma-continuous-conversion/
 */
#include <stdio.h>
#include "stm32f4xx.h"
#include "board.h"
#include "console.h"

/* Factory calibration in system memory, measured at VDDA = 3.3 V (F401 datasheet, 6.3.22-23) */
#define VREFINT_CAL (*(const uint16_t *)0x1FFF7A2Au)
#define TS_CAL1     (*(const uint16_t *)0x1FFF7A2Cu)  /* 30 C */
#define TS_CAL2     (*(const uint16_t *)0x1FFF7A2Eu)  /* 110 C */

#define PAIRS 64
static volatile uint16_t samples[PAIRS * 2];  /* VREFINT, TEMP, VREFINT, TEMP, ... */

static void adc_dma_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
    (void)RCC->AHB1ENR;

    /* ADC clock = PCLK2 / 4 = 21 MHz (max 36). Internal channels on. */
    ADC1_COMMON->CCR = ADC_CCR_ADCPRE_0 | ADC_CCR_TSVREFE;

    /* The temperature sensor needs >= 10 us of sampling: 480 cycles at 21 MHz = 22.9 us. */
    ADC1->SMPR1 = (7u << ADC_SMPR1_SMP17_Pos) | (7u << ADC_SMPR1_SMP18_Pos);
    ADC1->SQR1 = (2u - 1u) << ADC_SQR1_L_Pos;     /* 2 conversions */
    ADC1->SQR3 = (17u << 0) | (18u << 5);         /* 1st VREFINT, 2nd temperature */
    ADC1->CR1 = ADC_CR1_SCAN;

    /* DMA2 stream 0 channel 0 = ADC1. Half-words, memory increment, circular. */
    DMA2_Stream0->CR = 0;
    while (DMA2_Stream0->CR & DMA_SxCR_EN) {
    }
    DMA2_Stream0->PAR = (uint32_t)&ADC1->DR;
    DMA2_Stream0->M0AR = (uint32_t)samples;
    DMA2_Stream0->NDTR = PAIRS * 2;
    DMA2_Stream0->CR = (0u << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0
                     | DMA_SxCR_MINC | DMA_SxCR_CIRC;
    DMA2_Stream0->CR |= DMA_SxCR_EN;

    /* Continuous, DMA requests forever (DDS), on, then start */
    ADC1->CR2 = ADC_CR2_CONT | ADC_CR2_DMA | ADC_CR2_DDS | ADC_CR2_ADON;
    delay_ms(1);  /* ADC and temperature sensor start-up */
    ADC1->CR2 |= ADC_CR2_SWSTART;
}

struct reading {
    uint32_t vref_sum, ts_sum;  /* sums of PAIRS samples */
    uint32_t vdda_mv;
    int32_t temp_c100;          /* hundredths of a degree */
};

static struct reading measure(void)
{
    struct reading r = { 0, 0, 0, 0 };
    for (int i = 0; i < PAIRS; i++) {
        r.vref_sum += samples[2 * i];
        r.ts_sum += samples[2 * i + 1];
    }
    r.vdda_mv = (uint32_t)(3300ull * VREFINT_CAL * PAIRS / r.vref_sum);
    /* temperature reading as it would be at 3.3 V, in 1/100 of an LSB */
    int64_t ts33 = (int64_t)r.ts_sum * VREFINT_CAL * 100 / r.vref_sum;
    r.temp_c100 = (int32_t)(3000 + (ts33 - TS_CAL1 * 100) * 80 / (TS_CAL2 - TS_CAL1));
    return r;
}

static void print_c100(int32_t v)
{
    if (v < 0) {
        printf("-");
        v = -v;
    }
    printf("%ld.%02ld", (long)(v / 100), (long)(v % 100));
}

int main(void)
{
    board_init();
    console_init();
    adc_dma_init();

    int32_t tmin = 100000, tmax = -100000;
    uint32_t last = millis();

    for (;;) {
        if (console_opened())
            printf("\r\nstm32f4-bare-metal / 07-adc-internal\r\n"
                   "factory calibration: VREFINT_CAL %u, TS_CAL1 %u (30 C), TS_CAL2 %u (110 C)\r\n"
                   "average of %d samples per channel, once a second\r\n\r\n",
                   VREFINT_CAL, TS_CAL1, TS_CAL2, PAIRS);

        if (millis() - last < 1000)
            continue;
        last += 1000;
        struct reading r = measure();
        if (r.temp_c100 < tmin)
            tmin = r.temp_c100;
        if (r.temp_c100 > tmax)
            tmax = r.temp_c100;
        printf("VDDA %lu.%03lu V   chip ", (unsigned long)(r.vdda_mv / 1000), (unsigned long)(r.vdda_mv % 1000));
        print_c100(r.temp_c100);
        printf(" C   (min ");
        print_c100(tmin);
        printf(", max ");
        print_c100(tmax);
        printf(")   raw vrefint %lu, temp %lu\r\n", (unsigned long)(r.vref_sum / PAIRS),
               (unsigned long)(r.ts_sum / PAIRS));
        led_toggle();
    }
}
