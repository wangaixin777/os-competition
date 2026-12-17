#ifndef __PROC_H
#define __PROC_H

#include "types.h"
#include "param.h"
#include "riscv.h"
#include "spinlock.h"
#include "file.h"
#include "fat32.h"
#include "trap.h"


// Saved registers for kernel context switches.
struct context {
  uint64 ra;
  uint64 sp;

  // callee-saved
  uint64 s0;
  uint64 s1;
  uint64 s2;
  uint64 s3;
  uint64 s4;
  uint64 s5;
  uint64 s6;
  uint64 s7;
  uint64 s8;
  uint64 s9;
  uint64 s10;
  uint64 s11;
};

// Per-CPU state.
struct cpu {
  struct proc *proc;          // The process running on this cpu, or null.
  struct context context;     // swtch() here to enter scheduler().
  int noff;                   // Depth of push_off() nesting.
  int intena;                 // Were interrupts enabled before push_off()?
};

extern struct cpu cpus[NCPU];

enum procstate { UNUSED, SLEEPING, RUNNABLE, RUNNING, ZOMBIE };

// Per-process state
struct proc {
  struct spinlock lock;

  // p->lock must be held when using these:
  enum procstate state;        // Process state
  struct proc *parent;         // Parent process
  void *chan;                  // If non-zero, sleeping on chan
  int killed;                  // If non-zero, have been killed
  int xstate;                  // Exit status to be returned to parent's wait
  int pid;                     // Process ID


  // ================= C组：进程调度统计字段 =================
  // 时间单位：硬件时间计数，输出时转换为 tick。
// 统计字段由 p->lock 保护。

  uint64 stat_create_time;      // 首次进入 RUNNABLE 的时间
  uint64 stat_first_run_time;   // 首次获得 CPU 的时间
  uint64 stat_ready_since;      // 最近一次进入 RUNNABLE 的时间
  uint64 stat_ready_wait;       // 累计就绪等待时间
  uint64 stat_run_start;        // 最近一次开始运行的时间
  uint64 stat_cpu_time;         // 累计 CPU 运行时间
  uint64 stat_exit_time;        // 进程退出时间
  uint64 stat_dispatches;       // 实际获得 CPU 的次数
  int stat_initialized;         // 是否已经初始化统计数据

  // ========================================================

  // these are private to the process, so p->lock need not be held.
  uint64 kstack;               // Virtual address of kernel stack
  uint64 sz;                   // Size of process memory (bytes)
  pagetable_t pagetable;       // User page table
  pagetable_t kpagetable;      // Kernel page table
  struct trapframe *trapframe; // data page for trampoline.S
  struct context context;      // swtch() here to run process
  struct file *ofile[NOFILE];  // Open files
  struct dirent *cwd;          // Current directory
  char name[16];               // Process name (debugging)
  int tmask;                    // trace mask
    // lab3 调度算法字段（CP①②添加）
  int timeslice;                // CP① 时间片（RR 用）
  int priority;                 // CP② 优先级（priority scheduling 用，数值越小越高）
  int nice_value;               // 基础 nice 值，由子进程继承；p->lock 保护

  // MFQ 策略字段（sched_mfq.c 内读写；持有 p->lock 时再获取 mfq_lock）
  int mfq_level;                // 当前 MFQ 队列级别
  int mfq_remaining;            // 当前级别剩余的 CPU tick
  int mfq_slept;                // 阻塞休眠标记，唤醒入队时限制睡眠信用
  uint64 vruntime;              // 加权虚拟运行时间（定点单位，mfq_lock 保护）

  // 调度机制记录：本次运行段起始 r_time 周期，p->lock 保护
  uint64 run_start_time;        // 派发时写入，离开 CPU 时由 account 结算

};

void            reg_info(void);
int             cpuid(void);
void            exit(int);
int             fork(void);
int             growproc(int);
pagetable_t     proc_pagetable(struct proc *);
void            proc_freepagetable(pagetable_t, uint64);
int             kill(int);
struct cpu*     mycpu(void);
struct cpu*     getmycpu(void);
struct proc*    myproc();
void            procinit(void);
void            scheduler(void) __attribute__((noreturn));
void            sched(void);
void            setproc(struct proc*);
void            sleep(void*, struct spinlock*);
void            userinit(void);
int             wait(uint64);
void            wakeup(void*);
void            wakeup_io(void*);
void            yield(void);
int             setnice(int);
int             either_copyout(int user_dst, uint64 dst, void *src, uint64 len);
int             either_copyin(void *dst, int user_src, uint64 src, uint64 len);
void            procdump(void);
uint64          procnum(void);
void            test_proc_init(int);
// C组：导出进程调度统计信息
int             proc_sched_stat(char *buf, int maxlen);

#endif
