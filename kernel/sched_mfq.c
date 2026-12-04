#include "include/sched.h"
#include "include/types.h"
#include "include/proc.h"

const struct sched_ops mfq_scheduler = {
    .init = mfq_init,
    .pick_next = mfq_pick_next,
    .enqueue = mfq_enqueue,
    .time_tick = sched_tick,
};
