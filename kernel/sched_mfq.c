#include "include/types.h"
#include "include/param.h"
#include "include/riscv.h"
#include "include/proc.h"
#include "include/sched.h"
#include "include/printf.h"
#include "include/string.h"

#define MFQ_LEVELS 4
#define MFQ_AGING_TICKS 32
#define MFQ_NICE_MIN (-20)
#define MFQ_NICE_MAX 19
#define MFQ_VR_FIXED 1024ULL
#define MFQ_WEIGHT_COUNT (MFQ_NICE_MAX - MFQ_NICE_MIN + 1)

static const int mfq_quantum[MFQ_LEVELS] = {1, 2, 4, 8};

// round(1024 * 1.25^(-nice))，索引为 nice + 20
static const uint64 mfq_weights[MFQ_WEIGHT_COUNT] = {
  88818, 71054, 56843, 45475, 36380, 29104, 23283, 18626, 14901, 11921,
  9537, 7629, 6104, 4883, 3906, 3125, 2500, 2000, 1600, 1280,
  1024, 819, 655, 524, 419, 336, 268, 215, 172, 137,
  110, 88, 70, 56, 45, 36, 29, 23, 18, 15
};

struct mfq_entry {
  struct proc *proc;
  uint64 ready_at;
};

struct mfq_queue {
  struct mfq_entry entries[NPROC];
  int head;
  int count;
};

static struct spinlock mfq_lock;
static struct mfq_queue mfq_queues[MFQ_LEVELS];
// 每级单调递增的虚拟时间基准（mfq_lock 保护）
static uint64 mfq_vbase[MFQ_LEVELS];
// 已从队列取出、正在运行（或已被某 CPU 保留）的进程（mfq_lock 保护）
static struct proc *mfq_running[NPROC];

// Hold mfq_lock while changing queue membership or an enqueued level.
static void
mfq_push(int level, struct mfq_entry entry)
{
  struct mfq_queue *q = &mfq_queues[level];
  if(q->count == NPROC)
    panic("mfq queue full");
  q->entries[(q->head + q->count) % NPROC] = entry;
  q->count++;
}

// Remove one entry while preserving the relative order of the rest.
static void
mfq_remove_at(struct mfq_queue *q, int index)
{
  for(int i = index; i + 1 < q->count; i++)
    q->entries[(q->head + i) % NPROC] = q->entries[(q->head + i + 1) % NPROC];
  q->count--;
}

static void
mfq_running_add(struct proc *p)
{
  for(int i = 0; i < NPROC; i++){
    if(mfq_running[i] == p)
      return;
    if(mfq_running[i] == 0){
      mfq_running[i] = p;
      return;
    }
  }
  panic("mfq running full");
}

static void
mfq_running_remove(struct proc *p)
{
  for(int i = 0; i < NPROC; i++){
    if(mfq_running[i] == p){
      mfq_running[i] = 0;
      return;
    }
  }
#ifdef MFQ_CHECK
  panic("mfq check: missing reservation");
#endif
}

static uint64
mfq_weight_of(struct proc *p)
{
  int idx = p->nice_value - MFQ_NICE_MIN;
  if(idx < 0)
    idx = 0;
  if(idx >= MFQ_WEIGHT_COUNT)
    idx = MFQ_WEIGHT_COUNT - 1;
  return mfq_weights[idx];
}

// Convert elapsed r_time cycles into weighted virtual time (fixed point).
static uint64
mfq_vr_add(uint64 elapsed, uint64 weight)
{
  if(weight == 0)
    weight = 1024;
  return (elapsed * 1024ULL * MFQ_VR_FIXED) / weight;
}

static uint64
mfq_slice_budget(int level)
{
  return (uint64)mfq_quantum[level] * INTERVAL;
}

#ifdef MFQ_CHECK
extern struct proc proc[NPROC];

static int
mfq_proc_slot(struct proc *p)
{
  uintptr_t addr = (uintptr_t)p;
  uintptr_t base = (uintptr_t)proc;
  if(addr < base || addr - base >= sizeof(proc) ||
     (addr - base) % sizeof(*p) != 0)
    panic("mfq check: invalid proc");
  return (addr - base) / sizeof(*p);
}

// Under mfq_lock, a queued process stays RUNNABLE until it is reserved.
// Reservations can include state transitions under p->lock on another CPU.
static void
mfq_check_locked(void)
{
  uchar seen[NPROC] = {0};

  for(int level = 0; level < MFQ_LEVELS; level++){
    struct mfq_queue *q = &mfq_queues[level];
    if(q->head < 0 || q->head >= NPROC || q->count < 0 || q->count > NPROC)
      panic("mfq check: queue bounds");
    uint64 previous = 0;
    for(int i = 0; i < q->count; i++){
      struct mfq_entry *e = &q->entries[(q->head + i) % NPROC];
      struct proc *p = e->proc;
      if(seen[mfq_proc_slot(p)]++)
        panic("mfq check: duplicate");
      if(p->state != RUNNABLE || p->mfq_level != level || p->mfq_slept)
        panic("mfq check: queued proc");
      if(p->mfq_budget == 0 || p->mfq_budget > mfq_slice_budget(level))
        panic("mfq check: budget");
      if(e->ready_at < previous)
        panic("mfq check: queue order");
      previous = e->ready_at;
    }
  }
  for(int i = 0; i < NPROC; i++){
    struct proc *p = mfq_running[i];
    if(p && seen[mfq_proc_slot(p)]++)
      panic("mfq check: duplicate reservation");
  }
}
#else
#define mfq_check_locked() ((void)0)
#endif

static int
mfq_level_for_nice(int value)
{
  return (value > 0) + (value > 6) + (value > 13);
}

// Advance the level baseline to the minimum vruntime currently present in
// this level (queued or running). The baseline never moves backwards.
static void
mfq_refresh_base(int level)
{
  uint64 min = 0;
  int found = 0;
  struct mfq_queue *q = &mfq_queues[level];

  for(int i = 0; i < q->count; i++){
    struct proc *p = q->entries[(q->head + i) % NPROC].proc;
    if(!found || p->vruntime < min){
      min = p->vruntime;
      found = 1;
    }
  }
  for(int i = 0; i < NPROC; i++){
    struct proc *p = mfq_running[i];
    if(p && p->mfq_level == level){
      if(!found || p->vruntime < min){
        min = p->vruntime;
        found = 1;
      }
    }
  }
  if(found && min > mfq_vbase[level])
    mfq_vbase[level] = min;
}

static void
mfq_init(void)
{
  initlock(&mfq_lock, "mfq");
  memset(mfq_queues, 0, sizeof(mfq_queues));
  memset(mfq_running, 0, sizeof(mfq_running));
#ifdef MFQ_CHECK
  printf("[sched] MFQ queue checks enabled\n");
#endif
  for(int i = 0; i < MFQ_LEVELS; i++)
    mfq_vbase[i] = 0;
}

static void
mfq_apply_nice(struct proc *p)
{
  int new_level = mfq_level_for_nice(p->nice_value);

  acquire(&mfq_lock);
  int is_new = (p->state == UNUSED);
  p->mfq_level = new_level;
  p->mfq_budget = mfq_slice_budget(new_level);
  if(is_new){
    p->vruntime = mfq_vbase[new_level];
    p->mfq_slept = 0;
  }
  release(&mfq_lock);
}

static int
mfq_has_lower_vruntime(struct proc *p, int level)
{
  struct mfq_queue *q = &mfq_queues[level];

  for(int i = 0; i < q->count; i++){
    struct proc *other = q->entries[(q->head + i) % NPROC].proc;
    if(other != p && other->vruntime < p->vruntime)
      return 1;
  }
  for(int i = 0; i < NPROC; i++){
    struct proc *other = mfq_running[i];
    if(other && other != p && other->mfq_level == level &&
       other->vruntime < p->vruntime)
      return 1;
  }
  return 0;
}

static void
mfq_age(uint64 now)
{
  // 同级虽按入队时间排列，但仍需逐个检查等待时间和 vruntime。
  // 按级别下标从 1 到 3（优先级由高到低）遍历：被晋升的进程进入已经检查过的更高级别，因此同一轮只晋升一次。
  // 仅晋升该级中 vruntime 最小且等待超时的进程：若同级已有更小 vruntime
  // 的进程，则当前进程只是在按权重等待，不应通过 Aging 破坏权重份额。
  for(int level = 1; level < MFQ_LEVELS; level++){
    struct mfq_queue *q = &mfq_queues[level];
    int i = 0;
    while(i < q->count){
      struct mfq_entry *e = &q->entries[(q->head + i) % NPROC];
      struct proc *p = e->proc;
      uint64 waited = now - e->ready_at;
      if(waited < (uint64)MFQ_AGING_TICKS * INTERVAL ||
         mfq_has_lower_vruntime(p, level)){
        i++;
        continue;
      }
      mfq_remove_at(q, i);
      p->mfq_level = level - 1;
      p->mfq_budget = mfq_slice_budget(p->mfq_level);
      // 保留此前运行累积的 vruntime，让晋升后的进程继续按权重竞争。
      mfq_push(p->mfq_level, (struct mfq_entry){p, now});
#ifdef MFQ_TRACE
      printf("mfq aging pid=%d Q%d->Q%d waited=%d\n",
             p->pid, level, p->mfq_level, (int)(waited / INTERVAL));
#endif
    }
  }
  for(int level = 0; level < MFQ_LEVELS; level++)
    mfq_refresh_base(level);
}

static void
mfq_enqueue(struct proc *p)
{
  acquire(&mfq_lock);
  if(p->mfq_slept){
    // 真实阻塞唤醒：允许落后目标级基准最多一个标准权重时间片。
    p->mfq_slept = 0;
    uint64 credit = mfq_slice_budget(p->mfq_level) * MFQ_VR_FIXED;
    uint64 base = mfq_vbase[p->mfq_level];
    uint64 floor = base > credit ? base - credit : 0;
    if(p->vruntime < floor)
      p->vruntime = floor;
  }
  mfq_push(p->mfq_level, (struct mfq_entry){p, r_time()});
  mfq_check_locked();
  mfq_refresh_base(p->mfq_level);
  release(&mfq_lock);
}

// Popping reserves this process for the selecting CPU. Release mfq_lock
// before taking p->lock, since producers hold p->lock while enqueuing.
static struct proc *
mfq_pick_next(void)
{
  struct proc *p = 0;

  acquire(&mfq_lock);
  // Validate entries before selection or Aging can remove them.
  mfq_check_locked();
  mfq_age(r_time());
  for(int level = 0; level < MFQ_LEVELS; level++){
    struct mfq_queue *q = &mfq_queues[level];
    if(q->count == 0)
      continue;
    // 同级选择 vruntime 最小的进程；相同则优先先入队者（下标更小）。
    int best = 0;
    struct proc *best_proc = q->entries[q->head].proc;
    for(int i = 1; i < q->count; i++){
      struct proc *cand = q->entries[(q->head + i) % NPROC].proc;
      if(cand->vruntime < best_proc->vruntime){
        best = i;
        best_proc = cand;
      }
    }
    mfq_remove_at(q, best);
    p = best_proc;
    mfq_running_add(p);
    mfq_refresh_base(level);
    break;
  }
  mfq_check_locked();
  release(&mfq_lock);
  return p;
}

static void
mfq_queue_stat(int lengths[4])
{
  acquire(&mfq_lock);
  for(int i = 0; i < MFQ_LEVELS; i++)
    lengths[i] = mfq_queues[i].count;
  release(&mfq_lock);
}

static int
mfq_charge_slice(struct proc *p)
{
  uint64 now = r_time();
  uint64 elapsed = 0;

  acquire(&mfq_lock);
  if(p->run_start_time != 0 && now > p->run_start_time){
    elapsed = now - p->run_start_time;
    p->vruntime += mfq_vr_add(elapsed, mfq_weight_of(p));
    p->run_start_time = now;
    mfq_refresh_base(p->mfq_level);
  }
  int previous_level = p->mfq_level;
  // Keep the unused budget across voluntary yields, including sub-tick runs.
  if(elapsed < p->mfq_budget){
    p->mfq_budget -= elapsed;
    release(&mfq_lock);
    return 0;
  }
  if(p->mfq_level < MFQ_LEVELS - 1)
    p->mfq_level++;
  p->mfq_budget = mfq_slice_budget(p->mfq_level);
  if(p->mfq_level != previous_level){
    // 跨级降级保留完整 vruntime：本级运行累计的权重惩罚必须参与同级比较。
    mfq_refresh_base(previous_level);
    mfq_refresh_base(p->mfq_level);
  }
  release(&mfq_lock);
#ifdef MFQ_TRACE
  printf("mfq expire pid=%d Q%d->Q%d\n",
         p->pid, previous_level, p->mfq_level);
#endif
  return 1;
}

static void
mfq_leave(struct proc *p, int reason)
{
  if(reason == SCHED_LEAVE_YIELD)
    mfq_charge_slice(p);
}

static void
mfq_wake_io(struct proc *p)
{
  int old_level, new_level;

  acquire(&mfq_lock);
  old_level = p->mfq_level;
  if(!p->mfq_slept || old_level == 0){
    release(&mfq_lock);
    return;
  }
  new_level = old_level - 1;
  p->mfq_level = new_level;
  p->mfq_budget = mfq_slice_budget(new_level);
  mfq_refresh_base(old_level);
  mfq_refresh_base(new_level);
  release(&mfq_lock);
#ifdef MFQ_TRACE
  printf("mfq wake pid=%d Q%d->Q%d\n", p->pid, old_level, new_level);
#endif
}

// Settle actual running time (in r_time cycles) into vruntime.
// Called with p->lock held. When p->state is RUNNING this is a mid-run
// settlement (nice change), so the process stays in the running set.
static void
mfq_account(struct proc *p, uint64 elapsed)
{
  acquire(&mfq_lock);
  if(p->state != RUNNING){
    mfq_running_remove(p);
    mfq_check_locked();
  }
  if(elapsed > 0)
    p->vruntime += mfq_vr_add(elapsed, mfq_weight_of(p));
  if(p->state == SLEEPING)
    p->mfq_slept = 1;
  mfq_refresh_base(p->mfq_level);
  release(&mfq_lock);
}

#ifdef MFQ_TRACE
static void
mfq_trace_fork(struct proc *p)
{
  printf("mfq fork pid=%d nice=%d Q%d\n", p->pid, p->nice_value, p->mfq_level);
}

static void
mfq_trace_run(struct proc *p)
{
  printf("mfq run pid=%d Q%d remaining=%d\n",
         p->pid, p->mfq_level, (int)((p->mfq_budget + INTERVAL - 1) / INTERVAL));
}
#endif

const struct sched_ops mfq_scheduler = {
  .init = mfq_init,
  .pick_next = mfq_pick_next,
  .enqueue = mfq_enqueue,
  .tick = mfq_charge_slice,
  .leave = mfq_leave,
  .set_nice = mfq_apply_nice,
  .wake_io = mfq_wake_io,
#ifdef MFQ_TRACE
  .trace_fork = mfq_trace_fork,
  .trace_run = mfq_trace_run,
#endif
  .queue_stat = mfq_queue_stat,
  .account = mfq_account,
};
