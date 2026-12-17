
#include "include/types.h"
#include "include/param.h"
#include "include/memlayout.h"
#include "include/riscv.h"
#include "include/spinlock.h"
#include "include/proc.h"
#include "include/sched.h"

extern struct proc proc[NPROC];

// 记录上一次选中的进程下标
static int rr_last_index = -1;

/*
 * RR 调度器初始化
 */
static void
rr_init(void)
{
    rr_last_index = -1;
}

/*
 * RR 轮转选择下一个可运行进程
 */
static struct proc*
rr_pick_next(void)
{
    for(int offset = 1; offset <= NPROC; offset++) {
        int index = (rr_last_index + offset) % NPROC;
        struct proc *p = &proc[index];

        if(p->state == RUNNABLE) {
            rr_last_index = index;
            return p;
        }
    }

    return 0;
}

/*
 * RR 无显式就绪队列
 */
static void
rr_enqueue(struct proc *p)
{
    (void)p;
}

/*
 * 每次时钟中断主动让出 CPU
 */
static int
rr_tick(struct proc *p)
{
    (void)p;
    return 1;
}

const struct sched_ops rr_scheduler = {
    .init = rr_init,
    .pick_next = rr_pick_next,
    .enqueue = rr_enqueue,
    .tick = rr_tick,
};
