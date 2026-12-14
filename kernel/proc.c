
#include "include/types.h"
#include "include/param.h"
#include "include/memlayout.h"
#include "include/riscv.h"
#include "include/spinlock.h"
#include "include/proc.h"
#include "include/sched.h"
#include "include/intr.h"
#include "include/kalloc.h"
#include "include/printf.h"
#include "include/string.h"
#include "include/fat32.h"
#include "include/file.h"
#include "include/trap.h"
#include "include/vm.h"
#include "include/timer.h"


struct cpu cpus[NCPU];

struct proc proc[NPROC];

struct proc *initproc;

int nextpid = 1;
struct spinlock pid_lock;

// ========== 新增：全局当前调度器实例 ==========
const struct sched_ops *current_scheduler;
// ==========================================

extern void forkret(void);
extern void swtch(struct context*, struct context*);
static void wakeup1(struct proc *chan);
static void freeproc(struct proc *p);
static void yield_current(int from_timer);


#ifdef SCHED_MFQ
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

void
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
void
mfq_enqueue(struct proc *p)
{
  acquire(&mfq_lock);
  mfq_push(p->mfq_level, (struct mfq_entry){p, r_time()});
  release(&mfq_lock);
}

// Popping reserves this process for the selecting CPU. Release mfq_lock
// before taking p->lock, since producers hold p->lock while enqueuing.
struct proc *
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


/*
 * 时钟滴答处理：时间片检查入口
 */
static void
mfq_time_tick(void)
{
    yield_current(1);
}

// MFQ 调度器全局实例，对应 sched.h 中的 extern 声明
const struct sched_ops mfq_scheduler = {
    .init = mfq_init,
    .pick_next = mfq_pick_next,
    .enqueue = mfq_enqueue,
    .time_tick = mfq_time_tick,
};

#endif

extern char trampoline[]; // trampoline.S

// C组：使用系统统一的 tick 计数，与 uptime() 保持一致。
// 当前测试使用 CPUS=1，直接读取 ticks，避免反向获取 tickslock。
static uint64
stat_now(void)
{
  return ticks;
}
// Caller holds p->lock and is publishing a new RUNNABLE transition.
static void
make_runnable(struct proc *p)
{
  uint64 now = stat_now();

  // 第一次进入 RUNNABLE 时记录创建时间
  if(!p->stat_initialized){
    p->stat_create_time = now;
    p->stat_initialized = 1;
  }

  // 每次进入就绪状态，都重新记录等待起点
  p->stat_ready_since = now;

  p->state = RUNNABLE;
  current_scheduler->enqueue(p);
}


// C组：向统计缓冲区写入一个字符，始终保留字符串结束符。
static int
stat_buf_putc(char *buf, int maxlen, int *len, char ch)
{
  if(*len >= maxlen - 1)
    return -1;

  buf[*len] = ch;
  (*len)++;
  buf[*len] = '\0';
  return 0;
}

// 写入字符串。
static int
stat_buf_puts(char *buf, int maxlen, int *len, const char *s)
{
  while(*s) {
    if(stat_buf_putc(buf, maxlen, len, *s) < 0)
      return -1;
    s++;
  }
  return 0;
}

// 将 uint64 转换成十进制字符串。
static int
stat_buf_putu64(char *buf, int maxlen, int *len, uint64 value)
{
  char digits[20];
  int n = 0;

  do {
    digits[n++] = '0' + value % 10;
    value /= 10;
  } while(value > 0);

  while(n > 0) {
    if(stat_buf_putc(buf, maxlen, len, digits[--n]) < 0)
      return -1;
  }

  return 0;
}

// 写入一个 CSV 数值字段。
static int
stat_buf_field_u64(char *buf, int maxlen, int *len, uint64 value)
{
  if(stat_buf_putc(buf, maxlen, len, ',') < 0)
    return -1;

  return stat_buf_putu64(buf, maxlen, len, value);
}

// 写入一个 CSV 字符串字段。
static int
stat_buf_field_str(char *buf, int maxlen, int *len, const char *value)
{
  if(stat_buf_putc(buf, maxlen, len, ',') < 0)
    return -1;

  return stat_buf_puts(buf, maxlen, len, value);
}

// 获取进程状态名称。
static const char *
stat_state_name(enum procstate state)
{
  switch(state) {
  case UNUSED:
    return "UNUSED";
  case SLEEPING:
    return "SLEEPING";
  case RUNNABLE:
    return "RUNNABLE";
  case RUNNING:
    return "RUNNING";
  case ZOMBIE:
    return "ZOMBIE";
  default:
    return "UNKNOWN";
  }
}

// C组：收集进程统计数据并生成 CSV。
int
proc_sched_stat(char *buf, int maxlen)
{
  int len = 0;
  int qlen[4] = {0, 0, 0, 0};
  int process_count = 0;

  uint64 now = stat_now();

  if(buf == 0 || maxlen <= 0)
    return -1;

  buf[0] = '\0';

  // 1. 获取 MFQ 四级队列长度。
#ifdef SCHED_MFQ
  acquire(&mfq_lock);

  for(int i = 0; i < MFQ_LEVELS; i++)
    qlen[i] = mfq_queues[i].count;

  release(&mfq_lock);
#endif

  // 2. 输出队列信息。
  if(stat_buf_puts(buf, maxlen, &len,
                   "QUEUE,Q0,Q1,Q2,Q3\n") < 0)
    return -1;

  if(stat_buf_puts(buf, maxlen, &len, "QUEUE_LEN") < 0)
    return -1;

  for(int i = 0; i < 4; i++) {
    if(stat_buf_field_u64(buf, maxlen, &len, qlen[i]) < 0)
      return -1;
  }

  if(stat_buf_putc(buf, maxlen, &len, '\n') < 0)
    return -1;

  // 3. 输出进程统计表头。
  if(stat_buf_puts(buf, maxlen, &len,
       "PID,NAME,STATE,LEVEL,WAIT,RESPONSE,TURNAROUND,CPU,DISPATCHES\n") < 0)
    return -1;

  // 4. 遍历进程表。
  struct proc *p;

  for(p = proc; p < &proc[NPROC]; p++) {
    int pid;
    int level;
    int dispatches;
    enum procstate state;
    char name[16];

    uint64 wait_time;
    uint64 response_time;
    uint64 turnaround_time;
    uint64 cpu_time;

    acquire(&p->lock);

    // 跳过未初始化或已经释放的进程。
    if(p->state == UNUSED || !p->stat_initialized) {
      release(&p->lock);
      continue;
    }

    pid = p->pid;
    level = p->mfq_level;
    dispatches = (int)p->stat_dispatches;
    state = p->state;

    safestrcpy(name, p->name, sizeof(name));

    // 累计就绪等待时间。
    wait_time = p->stat_ready_wait;

    if(state == RUNNABLE && now >= p->stat_ready_since)
      wait_time += now - p->stat_ready_since;

    // 首次响应时间。
    response_time = 0;

    if(p->stat_dispatches > 0 &&
       p->stat_first_run_time >= p->stat_create_time) {
      response_time =
        p->stat_first_run_time - p->stat_create_time;
    }

    // 周转时间。
    uint64 end_time = now;

    if(state == ZOMBIE)
      end_time = p->stat_exit_time;

    turnaround_time = 0;

    if(end_time >= p->stat_create_time)
      turnaround_time = end_time - p->stat_create_time;

    // CPU 时间。
    cpu_time = p->stat_cpu_time;

    if(state == RUNNING &&
       p->stat_run_start > 0 &&
       now >= p->stat_run_start) {
      cpu_time += now - p->stat_run_start;
    }

    release(&p->lock);

    // 5. 统计数据已经是 tick 单位，直接写入 CSV。
    if(stat_buf_putu64(buf, maxlen, &len, pid) < 0)
      return -1;

    if(stat_buf_field_str(buf, maxlen, &len, name) < 0)
      return -1;

    if(stat_buf_field_str(buf, maxlen, &len,
                          stat_state_name(state)) < 0)
      return -1;

    if(stat_buf_field_u64(buf, maxlen, &len, level) < 0)
      return -1;

    if(stat_buf_field_u64(buf, maxlen, &len,
                          wait_time ) < 0)
      return -1;

    if(stat_buf_field_u64(buf, maxlen, &len,
                          response_time ) < 0)
      return -1;

    if(stat_buf_field_u64(buf, maxlen, &len,
                          turnaround_time ) < 0)
      return -1;

    if(stat_buf_field_u64(buf, maxlen, &len,
                          cpu_time ) < 0)
      return -1;

    if(stat_buf_field_u64(buf, maxlen, &len,
                          dispatches) < 0)
      return -1;

    if(stat_buf_putc(buf, maxlen, &len, '\n') < 0)
      return -1;

    process_count++;
  }

  // 6. 输出进程总数。
  if(stat_buf_puts(buf, maxlen, &len, "SUMMARY,PROCESSES,") < 0)
    return -1;

  if(stat_buf_putu64(buf, maxlen, &len, process_count) < 0)
    return -1;

  if(stat_buf_putc(buf, maxlen, &len, '\n') < 0)
    return -1;

  return len;
}

void reg_info(void) {
  printf("register info: {\n");
  printf("sstatus: %p\n", r_sstatus());
  printf("sip: %p\n", r_sip());
  printf("sie: %p\n", r_sie());
  printf("sepc: %p\n", r_sepc());
  printf("stvec: %p\n", r_stvec());
  printf("satp: %p\n", r_satp());
  printf("scause: %p\n", r_scause());
  printf("stval: %p\n", r_stval());
  printf("sp: %p\n", r_sp());
  printf("tp: %p\n", r_tp());
  printf("ra: %p\n", r_ra());
  printf("}\n");
}

// initialize the proc table at boot time.
void
procinit(void)
{
  struct proc *p;
  
  initlock(&pid_lock, "nextpid");
  for(p = proc; p < &proc[NPROC]; p++) {
      initlock(&p->lock, "proc");

      // Allocate a page for the process's kernel stack.
      // Map it high in memory, followed by an invalid
      // guard page.
      // char *pa = kalloc();
      // // printf("[procinit]kernel stack: %p\n", (uint64)pa);
      // if(pa == 0)
      //   panic("kalloc");
      // uint64 va = KSTACK((int) (p - proc));
      // // printf("[procinit]kvmmap va %p to pa %p\n", va, (uint64)pa);
      // kvmmap(va, (uint64)pa, PGSIZE, PTE_R | PTE_W);
      // p->kstack = va;
  }
  //kvminithart();

  memset(cpus, 0, sizeof(cpus));
  #ifdef DEBUG
  printf("procinit\n");
  #endif
}

// Must be called with interrupts disabled,
// to prevent race with process being moved
// to a different CPU.
int
cpuid()
{
  int id = r_tp();
  return id;
}

// Return this CPU's cpu struct.
// Interrupts must be disabled.
struct cpu*
mycpu(void) {
  int id = cpuid();
  struct cpu *c = &cpus[id];
  
  return c;
}

// Return the current struct proc *, or zero if none.
struct proc*
myproc(void) {
  push_off();
  struct cpu *c = mycpu();
  struct proc *p = c->proc;
  pop_off();
  return p;
}

int
allocpid() {
  int pid;
  
  acquire(&pid_lock);
  pid = nextpid;
  nextpid = nextpid + 1;
  release(&pid_lock);

  return pid;
}

// Look in the process table for an UNUSED proc.
// If found, initialize state required to run in the kernel,
// and return with p->lock held.
// If there are no free procs, or a memory allocation fails, return 0.
static struct proc*
allocproc(void)
{
  struct proc *p;

  for(p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if(p->state == UNUSED) {
      goto found;
    } else {
      release(&p->lock);
    }
  }
  return NULL;

found:
  p->pid = allocpid();
  p->priority = 0;       // 默认最高优先级（数值越小越高），与教案一致
  p->timeslice = 0;
  p->nice_value = 0;
    // C组：初始化进程统计数据
  p->stat_create_time = 0;
  p->stat_first_run_time = 0;
  p->stat_ready_since = 0;
  p->stat_ready_wait = 0;
  p->stat_run_start = 0;
  p->stat_cpu_time = 0;
  p->stat_exit_time = 0;
  p->stat_dispatches = 0;
  p->stat_initialized = 0;

#ifdef SCHED_MFQ
  mfq_apply_nice(p);
#endif

  // Allocate a trapframe page.
  if((p->trapframe = (struct trapframe *)kalloc()) == NULL){
    release(&p->lock);
    return NULL;
  }

  // An empty user page table.
  // And an identical kernel page table for this proc.
  if ((p->pagetable = proc_pagetable(p)) == NULL ||
      (p->kpagetable = proc_kpagetable()) == NULL) {
    freeproc(p);
    release(&p->lock);
    return NULL;
  }

  p->kstack = VKSTACK;

  // Set up new context to start executing at forkret,
  // which returns to user space.
  memset(&p->context, 0, sizeof(p->context));
  p->context.ra = (uint64)forkret;
  p->context.sp = p->kstack + PGSIZE;

  return p;
}

// free a proc structure and the data hanging from it,
// including user pages.
// p->lock must be held.
static void
freeproc(struct proc *p)
{
  if(p->trapframe)
    kfree((void*)p->trapframe);
  p->trapframe = 0;
  if (p->kpagetable) {
    kvmfree(p->kpagetable, 1);
  }
  p->kpagetable = 0;
  if(p->pagetable)
    proc_freepagetable(p->pagetable, p->sz);
  p->pagetable = 0;
  p->sz = 0;
  p->pid = 0;
  p->parent = 0;
  p->name[0] = 0;
  p->chan = 0;
  p->killed = 0;
  p->xstate = 0;
  p->priority = 0;       // 清零，避免进程槽复用时残留
  p->timeslice = 0;

    // C组：清理统计数据，防止进程槽复用时残留
  p->stat_create_time = 0;
  p->stat_first_run_time = 0;
  p->stat_ready_since = 0;
  p->stat_ready_wait = 0;
  p->stat_run_start = 0;
  p->stat_cpu_time = 0;
  p->stat_exit_time = 0;
  p->stat_dispatches = 0;
  p->stat_initialized = 0;

  p->state = UNUSED;
}

// Create a user page table for a given process,
// with no user memory, but with trampoline pages.
pagetable_t
proc_pagetable(struct proc *p)
{
  pagetable_t pagetable;

  // An empty page table.
  pagetable = uvmcreate();
  if(pagetable == 0)
    return NULL;

  // map the trampoline code (for system call return)
  // at the highest user virtual address.
  // only the supervisor uses it, on the way
  // to/from user space, so not PTE_U.
  if(mappages(pagetable, TRAMPOLINE, PGSIZE,
              (uint64)trampoline, PTE_R | PTE_X) < 0){
    uvmfree(pagetable, 0);
    return NULL;
  }

  // map the trapframe just below TRAMPOLINE, for trampoline.S.
  if(mappages(pagetable, TRAPFRAME, PGSIZE,
              (uint64)(p->trapframe), PTE_R | PTE_W) < 0){
    vmunmap(pagetable, TRAMPOLINE, 1, 0);
    uvmfree(pagetable, 0);
    return NULL;
  }

  return pagetable;
}

// Free a process's page table, and free the
// physical memory it refers to.
void
proc_freepagetable(pagetable_t pagetable, uint64 sz)
{
  vmunmap(pagetable, TRAMPOLINE, 1, 0);
  vmunmap(pagetable, TRAPFRAME, 1, 0);
  uvmfree(pagetable, sz);
}

// a user program that calls exec("/init")
// od -t xC initcode
uchar initcode[] = {
  0x17, 0x05, 0x00, 0x00, 0x13, 0x05, 0x45, 0x02,
  0x97, 0x05, 0x00, 0x00, 0x93, 0x85, 0x35, 0x02,
  0x93, 0x08, 0x70, 0x00, 0x73, 0x00, 0x00, 0x00,
  0x93, 0x08, 0x20, 0x00, 0x73, 0x00, 0x00, 0x00,
  0xef, 0xf0, 0x9f, 0xff, 0x2f, 0x69, 0x6e, 0x69,
  0x74, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00
};

// uchar printhello[] = {
//     0x13, 0x00, 0x00, 0x00,     // nop
//     0x13, 0x00, 0x00, 0x00,     // nop 
//     0x13, 0x00, 0x00, 0x00,     // nop 
//     // <start>
//     0x17, 0x05, 0x00, 0x00,     // auipc a0, 0x0 
//     0x13, 0x05, 0x05, 0x00,     // mv a0, a0 
//     0x93, 0x08, 0x60, 0x01,     // li a7, 22 
//     0x73, 0x00, 0x00, 0x00,     // ecall 
//     0xef, 0xf0, 0x1f, 0xff,     // jal ra, <start>
//     // <loop>
//     0xef, 0x00, 0x00, 0x00,     // jal ra, <loop>
// };


// void test_proc_init(int proc_num) {
//   if(proc_num > NPROC) panic("test_proc_init\n");
//   struct proc *p;
//   for(int i = 0; i < proc_num; i++) {
//     p = allocproc();
//     uvminit(p->pagetable, (uchar*)printhello, sizeof(printhello));
//     p->sz = PGSIZE;
//     p->trapframe->epc = 0x0;
//     p->trapframe->sp = PGSIZE;
//     safestrcpy(p->name, "test_code", sizeof(p->name));
//     p->state = RUNNABLE;
//     release(&p->lock);
//   }
//   initproc = proc;
//   printf("[test_proc]test_proc init done\n");
// }

// Set up first user process.
void
userinit(void)
{
  struct proc *p;

  p = allocproc();
  initproc = p;
  
  // allocate one user page and copy init's instructions
  // and data into it.
  uvminit(p->pagetable , p->kpagetable, initcode, sizeof(initcode));
  p->sz = PGSIZE;

  // prepare for the very first "return" from kernel to user.
  p->trapframe->epc = 0x0;      // user program counter
  p->trapframe->sp = PGSIZE;  // user stack pointer

  safestrcpy(p->name, "initcode", sizeof(p->name));

  p->tmask = 0;
  make_runnable(p);

  release(&p->lock);
  #ifdef DEBUG
  printf("userinit\n");
  #endif
}

// Grow or shrink user memory by n bytes.
// Return 0 on success, -1 on failure.
int
growproc(int n)
{
  uint sz;
  struct proc *p = myproc();

  sz = p->sz;
  if(n > 0){
    if((sz = uvmalloc(p->pagetable, p->kpagetable, sz, sz + n)) == 0) {
      return -1;
    }
  } else if(n < 0){
    sz = uvmdealloc(p->pagetable, p->kpagetable, sz, sz + n);
  }
  p->sz = sz;
  return 0;
}

// Create a new process, copying the parent.
// Sets up child kernel stack to return as if from fork() system call.
int
fork(void)
{
  int i, pid;
  struct proc *np;
  struct proc *p = myproc();

  // Allocate process.
  if((np = allocproc()) == NULL){
    return -1;
  }

  // Copy user memory from parent to child.
  if(uvmcopy(p->pagetable, np->pagetable, np->kpagetable, p->sz) < 0){
    freeproc(np);
    release(&np->lock);
    return -1;
  }
  np->sz = p->sz;

  np->parent = p;
  np->nice_value = p->nice_value;
#ifdef SCHED_MFQ
  mfq_apply_nice(np);
#endif

  // copy tracing mask from parent.
  np->tmask = p->tmask;

  // copy saved user registers.
  *(np->trapframe) = *(p->trapframe);

  // Cause fork to return 0 in the child.
  np->trapframe->a0 = 0;

  // increment reference counts on open file descriptors.
  for(i = 0; i < NOFILE; i++)
    if(p->ofile[i])
      np->ofile[i] = filedup(p->ofile[i]);
  np->cwd = edup(p->cwd);

  safestrcpy(np->name, p->name, sizeof(p->name));

  pid = np->pid;

#ifdef MFQ_TRACE
  printf("mfq fork pid=%d nice=%d Q%d\n", pid, np->nice_value, np->mfq_level);
#endif
  make_runnable(np);

  release(&np->lock);

  return pid;
}

// Pass p's abandoned children to init.
// Caller must hold p->lock.
void
reparent(struct proc *p)
{
  struct proc *pp;

  for(pp = proc; pp < &proc[NPROC]; pp++){
    // this code uses pp->parent without holding pp->lock.
    // acquiring the lock first could cause a deadlock
    // if pp or a child of pp were also in exit()
    // and about to try to lock p.
    if(pp->parent == p){
      // pp->parent can't change between the check and the acquire()
      // because only the parent changes it, and we're the parent.
      acquire(&pp->lock);
      pp->parent = initproc;
      // we should wake up init here, but that would require
      // initproc->lock, which would be a deadlock, since we hold
      // the lock on one of init's children (pp). this is why
      // exit() always wakes init (before acquiring any locks).
      release(&pp->lock);
    }
  }
}

// Exit the current process.  Does not return.
// An exited process remains in the zombie state
// until its parent calls wait().
void
exit(int status)
{
  struct proc *p = myproc();

  if(p == initproc)
    panic("init exiting");

  // Close all open files.
  for(int fd = 0; fd < NOFILE; fd++){
    if(p->ofile[fd]){
      struct file *f = p->ofile[fd];
      fileclose(f);
      p->ofile[fd] = 0;
    }
  }

  eput(p->cwd);
  p->cwd = 0;

  // we might re-parent a child to init. we can't be precise about
  // waking up init, since we can't acquire its lock once we've
  // acquired any other proc lock. so wake up init whether that's
  // necessary or not. init may miss this wakeup, but that seems
  // harmless.
  acquire(&initproc->lock);
  wakeup1(initproc);
  release(&initproc->lock);

  // grab a copy of p->parent, to ensure that we unlock the same
  // parent we locked. in case our parent gives us away to init while
  // we're waiting for the parent lock. we may then race with an
  // exiting parent, but the result will be a harmless spurious wakeup
  // to a dead or wrong process; proc structs are never re-allocated
  // as anything else.
  acquire(&p->lock);
  struct proc *original_parent = p->parent;
  release(&p->lock);
  
  // we need the parent's lock in order to wake it up from wait().
  // the parent-then-child rule says we have to lock it first.
  acquire(&original_parent->lock);

  acquire(&p->lock);

  // Give any children to init.
  reparent(p);

  // Parent might be sleeping in wait().
  wakeup1(original_parent);

  p->xstate = status;
  // C组：记录进程退出时间
  p->stat_exit_time = stat_now();
  p->state = ZOMBIE;

  release(&original_parent->lock);

  // Jump into the scheduler, never to return.
  sched();
  panic("zombie exit");
}

// Wait for a child process to exit and return its pid.
// Return -1 if this process has no children.
int
wait(uint64 addr)
{
  struct proc *np;
  int havekids, pid;
  struct proc *p = myproc();

  // hold p->lock for the whole time to avoid lost
  // wakeups from a child's exit().
  acquire(&p->lock);

  for(;;){
    // Scan through table looking for exited children.
    havekids = 0;
    for(np = proc; np < &proc[NPROC]; np++){
      // this code uses np->parent without holding np->lock.
      // acquiring the lock first would cause a deadlock,
      // since np might be an ancestor, and we already hold p->lock.
      if(np->parent == p){
        // np->parent can't change between the check and the acquire()
        // because only the parent changes it, and we're the parent.
        acquire(&np->lock);
        havekids = 1;
        if(np->state == ZOMBIE){
          // Found one.
          pid = np->pid;
          if(addr != 0 && copyout2(addr, (char *)&np->xstate, sizeof(np->xstate)) < 0) {
            release(&np->lock);
            release(&p->lock);
            return -1;
          }
          freeproc(np);
          release(&np->lock);
          release(&p->lock);
          return pid;
        }
        release(&np->lock);
      }
    }

    // No point waiting if we don't have any children.
    if(!havekids || p->killed){
      release(&p->lock);
      return -1;
    }
    
    // Wait for a child to exit.
    sleep(p, &p->lock);  //DOC: wait-sleep
  }
}

// ========== 新增：调度器初始化函数 ==========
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
// ==========================================

// Per-CPU process scheduler.
//   - picks one RUNNABLE process via the selected scheduler
//   - swtch to start running that process.
//   - eventually that process transfers control via swtch back to the scheduler.
void
scheduler(void)
{
  struct proc *p;
  struct cpu *c = mycpu();
  extern pagetable_t kernel_pagetable;

  c->proc = 0;

  for(;;){
    // Avoid deadlock by ensuring that devices can interrupt.
    intr_on();

    // ========== 新增：调用调度器选择下一个进程 ==========
    p = current_scheduler->pick_next();
    // ==========================================
    
    if(p) {
            // C组：保存退出进程的统计快照
      int emit_cstat = 0;
      int cstat_pid = 0;
      char cstat_name[16] = {0};
      uint64 cstat_wait = 0;
      uint64 cstat_response = 0;
      uint64 cstat_turnaround = 0;
      uint64 cstat_cpu = 0;
      uint64 cstat_dispatches = 0;
      acquire(&p->lock);
      if(p->state == RUNNABLE) {   // RR selects without holding p->lock.

        // C组：统计进程获得 CPU 前的等待时间
        uint64 now = stat_now();

        if(p->stat_initialized) {
          // 累计本次就绪等待时间
          if(now >= p->stat_ready_since)
            p->stat_ready_wait += now - p->stat_ready_since;

          // 第一次获得 CPU，记录首次运行时间
          if(p->stat_dispatches == 0)
            p->stat_first_run_time = now;

          // 记录实际调度次数
          p->stat_dispatches++;

          // 记录本次运行开始时间
          p->stat_run_start = now;
        }

        p->state = RUNNING;
        c->proc = p;
#ifdef MFQ_TRACE
        printf("mfq run pid=%d Q%d remaining=%d\n",
               p->pid, p->mfq_level, p->mfq_remaining);
#endif
        w_satp(MAKE_SATP(p->kpagetable));
        sfence_vma();
        swtch(&c->context, &p->context);
        w_satp(MAKE_SATP(kernel_pagetable));
        sfence_vma();
        // Process is done running for now.

        // 进程切换回来，累计本次 CPU 运行时间
        uint64 run_end = stat_now();
        if(p->stat_initialized &&
   p->stat_dispatches > 0 &&
   run_end >= p->stat_run_start) {
  p->stat_cpu_time += run_end - p->stat_run_start;
}
        p->stat_run_start = 0;

        c->proc = 0;

         // C组：进程退出后输出最终统计结果
      // 此时仍持有 p->lock
        if(p->state == ZOMBIE && p->stat_initialized) {
        emit_cstat = 1;
        cstat_pid = p->pid;
        safestrcpy(cstat_name, p->name, sizeof(cstat_name));

        cstat_wait = p->stat_ready_wait;
        cstat_response =p->stat_first_run_time - p->stat_create_time;
        cstat_turnaround =p->stat_exit_time - p->stat_create_time;
        cstat_cpu = p->stat_cpu_time;
        cstat_dispatches = p->stat_dispatches;
      }
      }
      release(&p->lock);

            // C组：释放进程锁后输出统计结果
      if(emit_cstat) {
      printf("CSTAT pid=%d name=%s wait=%d response=%d turnaround=%d cpu=%d dispatches=%d\n",
       cstat_pid,
       cstat_name,
       (int)cstat_wait,
(int)cstat_response,
(int)cstat_turnaround,
(int)cstat_cpu,
       (int)cstat_dispatches);
      }

    } else {
      // 无可跑进程，等中断
      intr_on();
      asm volatile("wfi");
    }
  }
}

// Switch to scheduler.  Must hold only p->lock
// and have changed proc->state. Saves and restores
// intena because intena is a property of this
// kernel thread, not this CPU. It should
// be proc->intena and proc->noff, but that would
// break in the few places where a lock is held but
// there's no process.
void
sched(void)
{
  int intena;
  struct proc *p = myproc();

  if(!holding(&p->lock))
    panic("sched p->lock");
  if(mycpu()->noff != 1)
    panic("sched locks");
  if(p->state == RUNNING)
    panic("sched running");
  if(intr_get())
    panic("sched interruptible");

  intena = mycpu()->intena;
  swtch(&p->context, &mycpu()->context);
  mycpu()->intena = intena;
}

static void
yield_current(int from_timer)
{
  struct proc *p = myproc();
  acquire(&p->lock);
#ifdef SCHED_MFQ
  if(from_timer){
    if(--p->mfq_remaining > 0){
      release(&p->lock);
      return;
    }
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
  }
#else
  (void)from_timer;
#endif
  make_runnable(p);
  sched();
  release(&p->lock);
}

// Voluntary yield retains the remaining time slice.
void
yield(void)
{
  yield_current(0);
}

void
sched_tick(void)
{
  yield_current(1);
}

int
setnice(int value)
{
  if(value < -20 || value > 19)
    return -1;

  struct proc *p = myproc();
  acquire(&p->lock);
  if(p->nice_value != value){
    p->nice_value = value;
#ifdef SCHED_MFQ
    mfq_apply_nice(p);
    make_runnable(p);
    sched();
#endif
  }
  release(&p->lock);
  return 0;
}

// A fork child's very first scheduling by scheduler()
// will swtch to forkret.
void
forkret(void)
{
  // printf("run in forkret\n");
  static int first = 1;

  // Still holding p->lock from scheduler.
  release(&myproc()->lock);

  if (first) {
    // File system initialization must be run in the context of a
    // regular process (e.g., because it calls sleep), and thus cannot
    // be run from main().
    // printf("[forkret]first scheduling\n");
    first = 0;
    fat32_init();
    myproc()->cwd = ename("/");
  }

  usertrapret();
}

// Atomically release lock and sleep on chan.
// Reacquires lock when awakened.
void
sleep(void *chan, struct spinlock *lk)
{
  struct proc *p = myproc();
  
  // Must acquire p->lock in order to
  // change p->state and then call sched.
  // Once we hold p->lock, we can be
  // guaranteed that we won't miss any wakeup
  // (wakeup locks p->lock),
  // so it's okay to release lk.
  if(lk != &p->lock){  //DOC: sleeplock0
    acquire(&p->lock);  //DOC: sleeplock1
    release(lk);
  }

  // Go to sleep.
  p->chan = chan;
  p->state = SLEEPING;

  sched();

  // Tidy up.
  p->chan = 0;

  // Reacquire original lock.
  if(lk != &p->lock){
    release(&p->lock);
    acquire(lk);
  }
}

// Wake up all processes sleeping on chan.
// Must be called without any p->lock.
static void
wakeup_channel(void *chan, int io)
{
  struct proc *p;

  for(p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if(p->state == SLEEPING && p->chan == chan) {
#ifdef SCHED_MFQ
      if(io && p->mfq_level > 0){
        p->mfq_level--;
        p->mfq_remaining = mfq_quantum[p->mfq_level];
#ifdef MFQ_TRACE
        printf("mfq wake pid=%d Q%d->Q%d\n",
               p->pid, p->mfq_level + 1, p->mfq_level);
#endif
      }
#else
      (void)io;
#endif
      make_runnable(p);
    }
    release(&p->lock);
  }
}

void
wakeup(void *chan)
{
  wakeup_channel(chan, 0);
}

void
wakeup_io(void *chan)
{
  wakeup_channel(chan, 1);
}

// Wake up p if it is sleeping in wait(); used by exit().
// Caller must hold p->lock.
static void
wakeup1(struct proc *p)
{
  if(!holding(&p->lock))
    panic("wakeup1");
  if(p->chan == p && p->state == SLEEPING) {
    make_runnable(p);
  }
}

// Kill the process with the given pid.
// The victim won't exit until it tries to return
// to user space (see usertrap() in trap.c).
int
kill(int pid)
{
  struct proc *p;

  for(p = proc; p < &proc[NPROC]; p++){
    acquire(&p->lock);
    if(p->pid == pid){
      p->killed = 1;
      if(p->state == SLEEPING){
        // Wake process from sleep().
        make_runnable(p);
      }
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

// Copy to either a user address, or kernel address,
// depending on usr_dst.
// Returns 0 on success, -1 on error.
int
either_copyout(int user_dst, uint64 dst, void *src, uint64 len)
{
  // struct proc *p = myproc();
  if(user_dst){
    // return copyout(p->pagetable, dst, src, len);
    return copyout2(dst, src, len);
  } else {
    memmove((char *)dst, src, len);
    return 0;
  }
}

// Copy from either a user address, or kernel address,
// depending on usr_src.
// Returns 0 on success, -1 on error.
int
either_copyin(void *dst, int user_src, uint64 src, uint64 len)
{
  // struct proc *p = myproc();
  if(user_src){
    // return copyin(p->pagetable, dst, src, len);
    return copyin2(dst, src, len);
  } else {
    memmove(dst, (char*)src, len);
    return 0;
  }
}

// Print a process listing to console.  For debugging.
// Runs when user types ^P on console.
// No lock to avoid wedging a stuck machine further.
void
procdump(void)
{
  static char *states[] = {
  [UNUSED]    "unused",
  [SLEEPING]  "sleep ",
  [RUNNABLE]  "runble",
  [RUNNING]   "run   ",
  [ZOMBIE]    "zombie"
  };
  struct proc *p;
  char *state;

  printf("\nPID\tSTATE\tNAME\tMEM\n");
  for(p = proc; p < &proc[NPROC]; p++){
    if(p->state == UNUSED)
      continue;
    if(p->state >= 0 && p->state < NELEM(states) && states[p->state])
      state = states[p->state];
    else
      state = "???";
    printf("%d\t%s\t%s\t%d", p->pid, state, p->name, p->sz);
    printf("\n");
  }
}

uint64
procnum(void)
{
  int num = 0;
  struct proc *p;

  for (p = proc; p < &proc[NPROC]; p++) {
    if (p->state != UNUSED) {
      num++;
    }
  }

  return num;
}

