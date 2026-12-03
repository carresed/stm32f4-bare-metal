/* See 09-mpu-faults for the step-by-step version. */
#include <stdio.h>
#include <string.h>
#include "stm32f4xx.h"
#include "fault.h"

extern uint32_t _sstack[], _estack[];

#define CRASH_MAGIC 0xFA017ED5u
static struct {
    uint32_t magic, type, cfsr, hfsr, mmfar, bfar, exc_return, sp, frame_ok, depth;
    uint32_t frame[8];
} crash __attribute__((section(".noinit")));

static volatile uint32_t depth;
const char fault_trigger_names[] = "overflow, null, nullcall, undef, div0, bus";

uint32_t fault_stack[128] __attribute__((aligned(8)));

__attribute__((used, noreturn)) void fault_save(uint32_t exc_return, uint32_t *sp, uint32_t type)
{
    MPU->CTRL = 0;
    __DSB();
    __ISB();
    crash.magic = CRASH_MAGIC;
    crash.type = type;
    crash.cfsr = SCB->CFSR;
    crash.hfsr = SCB->HFSR;
    crash.mmfar = SCB->MMFAR;
    crash.bfar = SCB->BFAR;
    crash.exc_return = exc_return;
    crash.sp = (uint32_t)sp;
    crash.depth = depth;
    crash.frame_ok = !(crash.cfsr & (SCB_CFSR_MSTKERR_Msk | SCB_CFSR_STKERR_Msk))
                   && (uint32_t)sp >= 0x20000000u && (uint32_t)sp <= (uint32_t)_estack - 32u;
    for (int i = 0; i < 8; i++)
        crash.frame[i] = crash.frame_ok ? sp[i] : 0;
    NVIC_SystemReset();
    for (;;) {
    }
}

#define FAULT_HANDLER(name, n)                                          \
    __attribute__((naked)) void name(void)                              \
    {                                                                   \
        __asm volatile("mov   r0, lr\n"                                 \
                       "tst   r0, #4\n"                                 \
                       "ite   eq\n"                                     \
                       "mrseq r1, msp\n"                                \
                       "mrsne r1, psp\n"                                \
                       "movw  r2, #:lower16:(fault_stack + 512)\n"      \
                       "movt  r2, #:upper16:(fault_stack + 512)\n"      \
                       "msr   msp, r2\n"                                \
                       "movs  r2, #" #n "\n"                            \
                       "b     fault_save\n");                           \
    }

FAULT_HANDLER(MemManage_Handler, 1)
FAULT_HANDLER(BusFault_Handler, 2)
FAULT_HANDLER(UsageFault_Handler, 3)
FAULT_HANDLER(HardFault_Handler, 4)

static void region(uint32_t n, uint32_t base, uint32_t size_log2)
{
    MPU->RNR = n;
    MPU->RBAR = base;
    MPU->RASR = MPU_RASR_XN_Msk | ((size_log2 - 1u) << MPU_RASR_SIZE_Pos) | MPU_RASR_ENABLE_Msk;
}

void fault_init(void)
{
    if (crash.magic != CRASH_MAGIC)
        memset(&crash, 0, sizeof crash);
    SCB->VTOR = FLASH_BASE;
    __DSB();
    MPU->CTRL = 0;
    region(0, 0x00000000u, 10);                                 /* 1 KB NULL guard */
    region(1, ((uint32_t)_sstack + 1023u) & ~1023u, 10);        /* 1 KB stack guard */
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
    __DSB();
    __ISB();
    SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk | SCB_SHCSR_BUSFAULTENA_Msk | SCB_SHCSR_USGFAULTENA_Msk;
    SCB->CCR |= SCB_CCR_DIV_0_TRP_Msk;
}

int fault_pending(void) { return crash.magic == CRASH_MAGIC; }
void fault_clear(void) { crash.magic = 0; }

void fault_print(void)
{
    static const char *const names[] = { "", "MemManage", "BusFault", "UsageFault", "HardFault" };
    printf("last crash: %s", names[crash.type < 5 ? crash.type : 0]);
    if (crash.depth)
        printf(" (recursion depth %lu)", (unsigned long)crash.depth);
    printf(". Decode it at https://carresed.github.io/cortex-m-fault-decoder/\r\n");
    printf("CFSR=0x%08lX\r\nHFSR=0x%08lX\r\nMMFAR=0x%08lX\r\nBFAR=0x%08lX\r\nEXC_RETURN=0x%08lX\r\n",
           (unsigned long)crash.cfsr, (unsigned long)crash.hfsr, (unsigned long)crash.mmfar,
           (unsigned long)crash.bfar, (unsigned long)crash.exc_return);
    if (crash.frame_ok) {
        for (int r = 0; r < 2; r++) {
            printf("0x%08lx:", (unsigned long)(crash.sp + 16u * r));
            for (int i = 0; i < 4; i++)
                printf("\t0x%08lx", (unsigned long)crash.frame[4 * r + i]);
            printf("\r\n");
        }
    } else {
        printf("(no stacked frame: the core could not push it, SP was 0x%08lX)\r\n", (unsigned long)crash.sp);
    }
}

static uint32_t recurse(uint32_t n)
{
    volatile uint8_t buf[128];
    buf[0] = (uint8_t)n;
    depth = n;
    if (n > 1000000u)
        return 0;
    return recurse(n + 1) + buf[0];
}

static uint32_t read_member(const uint32_t *s)
{
    return s[1];
}

int fault_trigger(const char *what)
{
    volatile uint32_t x = 0;
    depth = 0;
    if (!strcmp(what, "overflow")) {
        x = recurse(1);
    } else if (!strcmp(what, "null")) {
        x = read_member(0);
    } else if (!strcmp(what, "nullcall")) {
        void (*volatile fn)(void) = (void (*)(void))1;
        fn();
    } else if (!strcmp(what, "undef")) {
        __asm volatile(".short 0xDE00");
    } else if (!strcmp(what, "div0")) {
        volatile int a = 1, b = 0;
        x = (uint32_t)(a / b);
    } else if (!strcmp(what, "bus")) {
        x = *(volatile uint32_t *)0xC0000000u;
    } else {
        return 0;
    }
    (void)x;
    return 1;
}
