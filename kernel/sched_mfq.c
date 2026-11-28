#include "include/sched.h"
#include "include/types.h"
#include "include/proc.h"

void mfq_init(void);
void mfq_enqueue(struct proc *p);
struct proc *mfq_pick_next(void);

const struct sched_ops mfq_scheduler = {
    .init = mfq_init,
    .pick_next = mfq_pick_next,
    .enqueue = mfq_enqueue,
    .time_tick = sched_tick,
};
