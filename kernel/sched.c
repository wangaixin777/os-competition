#include "include/sched.h"
#include "include/printf.h"

const struct sched_ops *current_scheduler;

void
scheduler_init(void)
{
#ifdef SCHED_MFQ
    current_scheduler = &mfq_scheduler;
    printf("[sched] Using scheduler: Multi-Level Feedback Queue (MFQ)\n");
#else
    current_scheduler = &rr_scheduler;
    printf("[sched] Using scheduler: Round-Robin (RR)\n");
#endif

    current_scheduler->init();
}
