#include "include/types.h"
#include "include/param.h"
#include "include/riscv.h"
#include "include/spinlock.h"
#include "include/proc.h"
#include "include/sched.h"

// ========== MFQ 配置常量 ==========
#define MFQ_QUEUE_LEVELS    4       // 四级就绪队列
#define MFQ_DEFAULT_LEVEL   0       // 新进程默认进入最高优先级队列（0级最高）

// 每级队列的时间片长度（单位：时钟滴答）
// 优先级越低，时间片越长
static const int mfq_timeslice[MFQ_QUEUE_LEVELS] = {1, 2, 4, 8};

// ========== 全局数据结构 ==========
// 四级就绪队列头（每级一个链表头，使用进程的 next 指针串联）
static struct proc *mfq_ready_queues[MFQ_QUEUE_LEVELS];

// 外部全局进程表声明
extern struct proc proc[NPROC];

// ========== 内部辅助函数声明（静态，文件内可见） ==========
// 从指定队列中移除某个进程
static void mfq_queue_remove(struct proc *p, int level);
// 进程时间片耗尽时降级
static void mfq_downgrade(struct proc *p);

// ========== 对外标准接口实现 ==========

/*
 * MFQ 调度器初始化
 * 清空所有就绪队列，初始化全局状态
 */
static void
mfq_init(void)
{
    int i;
    for(i = 0; i < MFQ_QUEUE_LEVELS; i++) {
        mfq_ready_queues[i] = 0;
    }
}

/*
 * 选出下一个可运行进程
 * 规则：从高到低遍历四级队列，返回第一个非空队列的队首进程
 * 同级队列按 FIFO / RR 顺序调度
 */
static struct proc*
mfq_pick_next(void)
{
    int i;
    struct proc *p;

    for(i = 0; i < MFQ_QUEUE_LEVELS; i++) {
        if(mfq_ready_queues[i] != 0) {
            p = mfq_ready_queues[i];
            // 出队：队首进程离开就绪队列
            mfq_ready_queues[i] = p->next;
            p->next = 0;
            return p;
        }
    }
    return 0;
}

/*
 * 进程加入就绪队列
 * 规则：新进程默认进入最高优先级队列
 * 调用方已持有 p->lock，进程状态已置为 RUNNABLE
 */
static void
mfq_enqueue(struct proc *p)
{
    int level;
    struct proc *curr;

    // 默认最高优先级入队；若进程已有优先级则按当前优先级入队
    // TODO: 后续补充阻塞唤醒晋升、Aging 晋升后的优先级处理
    if(p->sched_level < 0 || p->sched_level >= MFQ_QUEUE_LEVELS) {
        p->sched_level = MFQ_DEFAULT_LEVEL;
    }
    level = p->sched_level;

    // 重置当前级时间片
    p->remain_ticks = mfq_timeslice[level];

    // 尾插法加入对应队列（FIFO）
    if(mfq_ready_queues[level] == 0) {
        mfq_ready_queues[level] = p;
        p->next = 0;
    } else {
        curr = mfq_ready_queues[level];
        while(curr->next != 0) {
            curr = curr->next;
        }
        curr->next = p;
        p->next = 0;
    }
}

/*
 * 进程脱离就绪队列
 * 场景：进程阻塞、退出、被调度选中出队外的其他移除场景
 * 调用方已持有 p->lock
 */
static void
mfq_dequeue(struct proc *p)
{
    if(p->sched_level < 0 || p->sched_level >= MFQ_QUEUE_LEVELS)
        return;

    mfq_queue_remove(p, p->sched_level);
    p->sched_level = -1;
    p->next = 0;
}

/*
 * 时钟滴答处理
 * 规则：当前进程剩余时间片递减，耗尽则降级并触发调度
 */
static void
mfq_time_tick(void)
{
    struct proc *p = myproc();

    if(p == 0 || p->state != RUNNING)
        return;

    p->remain_ticks--;
    if(p->remain_ticks <= 0) {
        // 时间片耗尽，降级处理
        mfq_downgrade(p);
        yield();
    }
}

// ========== 内部辅助函数实现 ==========

/*
 * 从指定级别的队列中移除某个进程
 */
static void
mfq_queue_remove(struct proc *p, int level)
{
    struct proc *curr, *prev;

    if(mfq_ready_queues[level] == 0)
        return;

    // 队首就是目标进程
    if(mfq_ready_queues[level] == p) {
        mfq_ready_queues[level] = p->next;
        return;
    }

    // 遍历查找目标进程
    prev = mfq_ready_queues[level];
    curr = prev->next;
    while(curr != 0) {
        if(curr == p) {
            prev->next = curr->next;
            return;
        }
        prev = curr;
        curr = curr->next;
    }
}

/*
 * 进程时间片耗尽，降级到下一级队列
 */
static void
mfq_downgrade(struct proc *p)
{
    // 已经是最低级则不再降级
    if(p->sched_level < MFQ_QUEUE_LEVELS - 1) {
        p->sched_level++;
    }
}

// ========== MFQ 调度器全局实例 ==========
const struct sched_ops mfq_scheduler = {
    .init = mfq_init,
    .pick_next = mfq_pick_next,
    .enqueue = mfq_enqueue,
    .dequeue = mfq_dequeue,
    .time_tick = mfq_time_tick,
};
