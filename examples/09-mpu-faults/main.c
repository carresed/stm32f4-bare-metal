/*
 * 09-mpu-faults: the MPU turns two silent bugs into clean faults, and every fault leaves a dump
 * ready for https://carresed.github.io/cortex-m-fault-decoder/
 *
 * MPU regions (no access, execute never, also for privileged code):
 *   0  0x00000000, 1 KB    NULL guard. Without it, reading address 0 on an STM32 silently returns
 *                          the vector table (flash is aliased there) and the bug goes unnoticed.
 *   1  stack bottom, 1 KB  stack guard. Without it, a stack overflow silently overwrites the data
 *                          below the stack and crashes much later, somewhere else.
 *                          It must be larger than the largest stack frame: a function that
 *                          allocates more than the guard but writes only part of it can step
 *                          over the guard without touching it (a 32 B guard did, on this board).
 * MemManage, BusFault and UsageFault get their own handlers (SHCSR) instead of all becoming
 * HardFault. The handler saves the fault registers and the stacked frame in RAM that the startup
 * code does not clear, resets, and the next boot prints them in the decoder's input format.
 *
 *     ./flash.sh mpu-faults
 *     screen /dev/cu.usbmodem101 115200
 * Commands: overflow, null, nullcall, undef, div0, bus, status, clear
 * After a crash the USB port disappears: reopen the terminal to see the dump.
 *
 * Blog: https://blog.carrese.eu/articles/2026-06-23-stm32-mpu-memory-protection-configuration/
 *       https://blog.carrese.eu/articles/2026-06-22-stm32-hardfault-debug-register-level/
 */
#include <stdio.h>
#include <string.h>
#include "stm32f4xx.h"
#include "board.h"
#include "console.h"

extern uint32_t _sstack[], _estack[];  /* from the linker script */

#define CRASH_MAGIC 0xFA017ED5u
static struct {
    uint32_t magic, type, cfsr, hfsr, mmfar, bfar, exc_return, sp, frame_ok, depth;
    uint32_t frame[8];  /* R0 R1 R2 R3 R12 LR PC xPSR */
} crash __attribute__((section(".noinit")));

static volatile uint32_t depth;  /* recursion depth reached by `overflow` */
static uint32_t guard;

/* ---------- fault handlers ---------- */

/* Small stack for the handlers: after a stack overflow MSP points into the guard region. */
uint32_t fault_stack[128] __attribute__((aligned(8)));

__attribute__((used, noreturn)) void fault_save(uint32_t exc_return, uint32_t *sp, uint32_t type)
{
    MPU->CTRL = 0;  /* from here on we may read the guard region */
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
    /* With MSTKERR/STKERR the core could not push the frame: what is there is not a frame. */
    crash.frame_ok = !(crash.cfsr & (SCB_CFSR_MSTKERR_Msk | SCB_CFSR_STKERR_Msk))
                   && (uint32_t)sp >= 0x20000000u && (uint32_t)sp <= (uint32_t)_estack - 32u;
    for (int i = 0; i < 8; i++)
        crash.frame[i] = crash.frame_ok ? sp[i] : 0;
    NVIC_SystemReset();
    for (;;) {
    }
}

/* No C prologue: nothing may be pushed before MSP is moved to fault_stack.
 * r0 = EXC_RETURN, r1 = the stack the frame was pushed on (bit 2 of EXC_RETURN), r2 = type. */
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

/* ---------- MPU ---------- */

static void mpu_region(uint32_t n, uint32_t base, uint32_t size_log2)
{
    MPU->RNR = n;
    MPU->RBAR = base;  /* aligned to the region size */
    MPU->RASR = MPU_RASR_XN_Msk                       /* never execute */
              | (0u << MPU_RASR_AP_Pos)               /* no access, privileged or not */
              | ((size_log2 - 1u) << MPU_RASR_SIZE_Pos)
              | MPU_RASR_ENABLE_Msk;
}

static void mpu_init(void)
{
    /* Exceptions must not fetch their vectors through address 0 any more */
    SCB->VTOR = FLASH_BASE;
    __DSB();

    guard = ((uint32_t)_sstack + 1023u) & ~1023u;  /* aligned to its size */
    MPU->CTRL = 0;
    mpu_region(0, 0x00000000u, 10);  /* 1 KB NULL guard */
    mpu_region(1, guard, 10);        /* 1 KB stack guard */
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;  /* default map everywhere else */
    __DSB();
    __ISB();

    SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk | SCB_SHCSR_BUSFAULTENA_Msk | SCB_SHCSR_USGFAULTENA_Msk;
    SCB->CCR |= SCB_CCR_DIV_0_TRP_Msk;
}

/* ---------- the bugs ---------- */

static uint32_t recurse(uint32_t n)
{
    volatile uint8_t buf[128];  /* 128 B of stack per call, plus the frame */
    buf[0] = (uint8_t)n;
    depth = n;
    if (n > 1000000u)  /* never reached: the stack ends long before. Keeps -Winfinite-recursion quiet */
        return 0;
    return recurse(n + 1) + buf[0];  /* used after the call: no tail call */
}

struct sensor { uint32_t id, value; };

static uint32_t read_value(const struct sensor *s)
{
    return s->value;  /* s == NULL: reads address 4 */
}

static void crash_now(const char *what)
{
    volatile uint32_t x = 0;
    depth = 0;
    if (!strcmp(what, "overflow")) {
        x = recurse(1);
    } else if (!strcmp(what, "null")) {
        x = read_value(0);
    } else if (!strcmp(what, "nullcall")) {
        void (*volatile fn)(void) = (void (*)(void))1;  /* a NULL callback, Thumb bit set */
        fn();
    } else if (!strcmp(what, "undef")) {
        __asm volatile(".short 0xDE00");
    } else if (!strcmp(what, "div0")) {
        volatile int a = 1, b = 0;
        x = (uint32_t)(a / b);
    } else if (!strcmp(what, "bus")) {
        x = *(volatile uint32_t *)0xC0000000u;  /* nothing mapped there */
    }
    printf("no fault?! (%lu)\r\n", (unsigned long)x);
}

/* ---------- console ---------- */

static void print_crash(void)
{
    static const char *const names[] = { "", "MemManage", "BusFault", "UsageFault", "HardFault" };
    printf("last crash: %s", names[crash.type < 5 ? crash.type : 0]);
    if (crash.depth)
        printf(" (recursion depth %lu)", (unsigned long)crash.depth);
    printf(". Paste from CFSR into https://carresed.github.io/cortex-m-fault-decoder/\r\n\r\n");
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
    printf("\r\n");
}

static void status(void)
{
    uint32_t sp = __get_MSP();
    printf("MPU: region 0 NULL guard 0x00000000-0x000003FF, region 1 stack guard 0x%08lX-0x%08lX\r\n",
           (unsigned long)guard, (unsigned long)(guard + 1023));
    printf("stack: top 0x%08lX, SP now 0x%08lX, %lu bytes left above the guard\r\n",
           (unsigned long)(uint32_t)_estack, (unsigned long)sp, (unsigned long)(sp - guard - 1024));
}

#define HELP "commands: overflow, null, nullcall, undef, div0, bus, status, clear\r\n"

int main(void)
{
    board_init();
    mpu_init();
    console_init();
    if (crash.magic != CRASH_MAGIC)
        memset(&crash, 0, sizeof crash);  /* power-on: RAM holds garbage */

    char line[32];
    for (;;) {
        if (console_opened()) {
            printf("\r\nstm32f4-bare-metal / 09-mpu-faults\r\n");
            if (crash.magic == CRASH_MAGIC)
                print_crash();
            status();
            printf(HELP "> ");
        }
        int n = console_readline(line, sizeof line);
        if (n < 0)
            continue;
        if (!strcmp(line, "status")) {
            status();
        } else if (!strcmp(line, "clear")) {
            crash.magic = 0;
            printf("crash record cleared\r\n");
        } else if (!strcmp(line, "overflow") || !strcmp(line, "null") || !strcmp(line, "nullcall")
                   || !strcmp(line, "undef") || !strcmp(line, "div0") || !strcmp(line, "bus")) {
            printf("%s...\r\n", line);
            delay_ms(20);  /* let USB send it */
            crash_now(line);
        } else if (n) {
            printf(HELP);
        }
        printf("> ");
    }
}
