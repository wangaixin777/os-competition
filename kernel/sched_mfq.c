#include "include/types.h"
#include "include/proc.h"
#include "include/sched.h"
#include "include/printf.h"
#include "include/string.h"

#define MFQ_LEVELS 4
#define MFQ_AGING_TICKS 32

static const int mfq_quantum[MFQ_LEVELS] = {1, 2, 4, 8};

static void
mfq_apply_nice(struct proc *p)
{
  int value = p->nice_value;
  int level = (value > 0) + (value > 6) + (value > 13);
  p->mfq_level = level;
  p->mfq_remaining = mfq_quantum[level];
}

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

static void
mfq_init(void)
{
  initlock(&mfq_lock, "mfq");
  memset(mfq_queues, 0, sizeof(mfq_queues));
}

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

static struct mfq_entry
mfq_pop(struct mfq_queue *q)
{
  struct mfq_entry entry = q->entries[q->head];
  q->head = (q->head + 1) % NPROC;
  q->count--;
  return entry;
}

static void
mfq_age(uint64 now)
{
  // Within each queue, older entries precede newer ones. Visit high
  // levels first so an entry promoted by this pass moves only once.
  for(int level = 1; level < MFQ_LEVELS; level++){
    struct mfq_queue *q = &mfq_queues[level];
    while(q->count > 0){
      uint64 waited = now - q->entries[q->head].ready_at;
      if(waited < (uint64)MFQ_AGING_TICKS * INTERVAL)
        break;
      struct proc *p = mfq_pop(q).proc;
      p->mfq_level = level - 1;
      p->mfq_remaining = mfq_quantum[p->mfq_level];
      mfq_push(p->mfq_level, (struct mfq_entry){p, now});
#ifdef MFQ_TRACE
      printf("mfq aging pid=%d Q%d->Q%d waited=%d\n",
             p->pid, level, p->mfq_level, (int)(waited / INTERVAL));
#endif
    }
  }
}
static void
mfq_enqueue(struct proc *p)
{
  acquire(&mfq_lock);
  mfq_push(p->mfq_level, (struct mfq_entry){p, r_time()});
  release(&mfq_lock);
}

// Popping reserves this process for the selecting CPU. Release mfq_lock
// before taking p->lock, since producers hold p->lock while enqueuing.
static struct proc *
mfq_pick_next(void)
{
  struct proc *p = 0;

  acquire(&mfq_lock);
  mfq_age(r_time());
  for(int level = 0; level < MFQ_LEVELS; level++){
    struct mfq_queue *q = &mfq_queues[level];
    if(q->count == 0)
      continue;
    p = mfq_pop(q).proc;
    break;
  }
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
mfq_tick(struct proc *p)
{
  if(--p->mfq_remaining > 0)
    return 0;
#ifdef MFQ_TRACE
  int previous_level = p->mfq_level;
#endif
  if(p->mfq_level < MFQ_LEVELS - 1)
    p->mfq_level++;
  p->mfq_remaining = mfq_quantum[p->mfq_level];
#ifdef MFQ_TRACE
  printf("mfq expire pid=%d Q%d->Q%d\n",
         p->pid, previous_level, p->mfq_level);
#endif
  return 1;
}

static void
mfq_wake_io(struct proc *p)
{
  if(p->mfq_level == 0)
    return;
  p->mfq_level--;
  p->mfq_remaining = mfq_quantum[p->mfq_level];
#ifdef MFQ_TRACE
  printf("mfq wake pid=%d Q%d->Q%d\n",
         p->pid, p->mfq_level + 1, p->mfq_level);
#endif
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
         p->pid, p->mfq_level, p->mfq_remaining);
}
#endif

const struct sched_ops mfq_scheduler = {
  .init = mfq_init,
  .pick_next = mfq_pick_next,
  .enqueue = mfq_enqueue,
  .tick = mfq_tick,
  .set_nice = mfq_apply_nice,
  .wake_io = mfq_wake_io,
#ifdef MFQ_TRACE
  .trace_fork = mfq_trace_fork,
  .trace_run = mfq_trace_run,
#endif
  .queue_stat = mfq_queue_stat,
};
