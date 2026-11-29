#ifndef __KERN_DRIVER_CLOCK_H__
#define __KERN_DRIVER_CLOCK_H__

#include <defs.h>

extern volatile size_t ticks;
#define CLOCK_FREQ 10000000ULL
#define TIMER_HZ 100
uint64_t clock_read(void);
uint64_t clock_msec(void);

void clock_init(void);
void clock_set_next_event(void);

#endif /* !__KERN_DRIVER_CLOCK_H__ */
