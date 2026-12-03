/* MPU NULL and stack guards, fault handlers that survive a stack overflow, crash record in
 * .noinit printed after the reset in cortex-m-fault-decoder's format. From 09-mpu-faults. */
#ifndef FAULT_H
#define FAULT_H

void fault_init(void);
int fault_pending(void);      /* 1 if the last reset was caused by a fault */
void fault_print(void);
void fault_clear(void);

/* Trigger a fault on purpose: overflow, null, nullcall, undef, div0, bus. Returns 0 if the
 * name is unknown. Does not return otherwise. */
int fault_trigger(const char *name);
extern const char fault_trigger_names[];

#endif
