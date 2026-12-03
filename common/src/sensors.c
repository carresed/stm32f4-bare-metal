/* See 07-adc-internal for the step-by-step version. */
#include "stm32f4xx.h"
#include "sensors.h"
#include "board.h"

#define VREFINT_CAL (*(const uint16_t *)0x1FFF7A2Au)
#define TS_CAL1     (*(const uint16_t *)0x1FFF7A2Cu)  /* 30 C at 3.3 V */
#define TS_CAL2     (*(const uint16_t *)0x1FFF7A2Eu)  /* 110 C at 3.3 V */
#define PAIRS 64

static volatile uint16_t samples[PAIRS * 2];

void sensors_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA2EN;
    (void)RCC->AHB1ENR;
    ADC1_COMMON->CCR = ADC_CCR_ADCPRE_0 | ADC_CCR_TSVREFE;
    ADC1->SMPR1 = (7u << ADC_SMPR1_SMP17_Pos) | (7u << ADC_SMPR1_SMP18_Pos);
    ADC1->SQR1 = 1u << ADC_SQR1_L_Pos;
    ADC1->SQR3 = 17u | (18u << 5);
    ADC1->CR1 = ADC_CR1_SCAN;
    DMA2_Stream0->CR = 0;
    while (DMA2_Stream0->CR & DMA_SxCR_EN) {
    }
    DMA2_Stream0->PAR = (uint32_t)&ADC1->DR;
    DMA2_Stream0->M0AR = (uint32_t)samples;
    DMA2_Stream0->NDTR = PAIRS * 2;
    DMA2_Stream0->CR = DMA_SxCR_MSIZE_0 | DMA_SxCR_PSIZE_0 | DMA_SxCR_MINC | DMA_SxCR_CIRC;
    DMA2_Stream0->CR |= DMA_SxCR_EN;
    ADC1->CR2 = ADC_CR2_CONT | ADC_CR2_DMA | ADC_CR2_DDS | ADC_CR2_ADON;
    delay_ms(1);
    ADC1->CR2 |= ADC_CR2_SWSTART;
    delay_ms(5);  /* fill the buffer once */
}

void sensors_read(uint32_t *vdda_mv, int32_t *temp_c100)
{
    uint32_t vref = 0, ts = 0;
    for (int i = 0; i < PAIRS; i++) {
        vref += samples[2 * i];
        ts += samples[2 * i + 1];
    }
    *vdda_mv = (uint32_t)(3300ull * VREFINT_CAL * PAIRS / vref);
    int64_t ts33 = (int64_t)ts * VREFINT_CAL * 100 / vref;
    *temp_c100 = (int32_t)(3000 + (ts33 - TS_CAL1 * 100) * 80 / (TS_CAL2 - TS_CAL1));
}
