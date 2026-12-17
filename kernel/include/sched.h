#ifndef SCHED_H
#define SCHED_H

struct proc;

/*
 * 调度器统一操作接口
 * 所有调度算法（RR / MFQ）都实现这套函数，上层统一调用
 * 对应实验指导书「机制与策略分离」：上层机制不变，下层策略可替换
 */
struct sched_ops {
    // 初始化调度器（系统启动时调用一次）
    void (*init)(void);

    // 选出下一个进程。有显式队列的策略同时将其出队。
    struct proc* (*pick_next)(void);

    // 调用方持有进程锁，进程已经转为 RUNNABLE。
    void (*enqueue)(struct proc *p);

    // Called with p->lock held. Return nonzero to requeue the current process.
    int (*tick)(struct proc *p);

    // Optional hooks called while the process is outside the ready queue.
    void (*set_nice)(struct proc *p);
    void (*wake_io)(struct proc *p);
    void (*trace_fork)(struct proc *p);
    void (*trace_run)(struct proc *p);

    // Optional snapshot of the four ready-queue lengths.
    void (*queue_stat)(int lengths[4]);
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
