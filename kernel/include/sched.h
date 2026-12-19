#ifndef SCHED_H
#define SCHED_H

#include "types.h"

struct proc;

/*
 * 调度器统一操作接口
 * 所有调度算法（RR / MFQ）都实现这套函数，上层统一调用
 * 对应实验指导书「机制与策略分离」：上层机制不变，下层策略可替换
 */
enum sched_leave_reason {
  SCHED_LEAVE_YIELD = 1,  // 主动 yield()，未阻塞，仍携带剩余时间片
  SCHED_LEAVE_BLOCK = 2   // 阻塞 sleep()，进程状态将保持 SLEEPING 直到被唤醒
};

struct sched_ops {
    // 初始化调度器（系统启动时调用一次）
    void (*init)(void);

    // 选出下一个进程。有显式队列的策略同时将其出队。
    struct proc* (*pick_next)(void);

    // 调用方持有进程锁，进程已经转为 RUNNABLE。
    void (*enqueue)(struct proc *p);

    // Called with p->lock held. Return nonzero to requeue the current process.
    int (*tick)(struct proc *p);

    // Optional accounting before a voluntary yield, with p->lock held.
    void (*yield)(struct proc *p);

    // Optional hooks called while the process is outside the ready queue.
    void (*set_nice)(struct proc *p);
    void (*wake_io)(struct proc *p);
    void (*trace_fork)(struct proc *p);
    void (*trace_run)(struct proc *p);

    // Optional distinction hook for anti-yield accounting. Called with
    // p->lock held exactly once before the process leaves the CPU:
    //   SCHED_LEAVE_YIELD: voluntary yield(), p->state == RUNNING and
    //     run_start_time still valid; policy may charge/degrade on yield.
    //   SCHED_LEAVE_BLOCK: blocking sleep(), p->state == SLEEPING and
    //     run_start_time still valid; policy may mark a real block.
    // Must not block, sleep, allocate, or release p->lock. Lock order is
    // p->lock -> policy lock.
    void (*leave)(struct proc *p, int reason);

    // Optional snapshot of the four ready-queue lengths.
    void (*queue_stat)(int lengths[4]);

    // Optional accounting hook: called with p->lock held when the process
    // leaves the CPU (p->state is no longer RUNNING), or while it is still
    // RUNNING right before its nice value changes. elapsed is the number of
    // r_time() cycles since the previous settlement.
    void (*account)(struct proc *p, uint64 elapsed);
};

// 全局当前调度器实例
extern const struct sched_ops *current_scheduler;
// ========== 新增：两个调度器实例的外部声明 ==========
extern const struct sched_ops rr_scheduler;
extern const struct sched_ops mfq_scheduler;
// ==================================================

// 调度器初始化入口
void scheduler_init(void);
void sched_tick(void);

#endif
