## 1. PCB 与就绪进程

进程控制块（PCB）定义在 `kernel/include/proc.h` 的 `struct proc` 中。`state` 记录进程状态，`chan` 记录阻塞时等待的事件通道，`context` 保存进程切换时所需的内核寄存器。每个 CPU 也有自己的调度器上下文 `c->context`，用于在调度器与进程之间切换。

当前基线通过进程表中的 `RUNNABLE` 状态识别就绪进程。`kernel/proc.c` 中的 `pick_next_proc()` 每次从进程表头部扫描，返回第一个处于 `RUNNABLE` 状态的进程。扫描完仍无候选时，返回 `0`。

## 2. 选取进程与上下文切换

`scheduler()` 选出候选进程后，获取 `p->lock` 并复查该进程是否仍处于 `RUNNABLE` 状态。复查通过后，将其标记为 `RUNNING`，更新当前 CPU 的 `c->proc`，切换页表，然后调用 `swtch(&c->context, &p->context)` 进入进程。

进程让出 CPU、阻塞或退出时，通过 `sched()` 切回调度器。调度器从 `swtch()` 后继续执行，恢复内核页表、清空 `c->proc`、释放进程锁，然后开始下一轮调度。

## 3. 时钟中断与抢占

`kernel/trap.c` 中的 `devintr()` 识别到时钟中断后，调用 `timer_tick()` 并返回 `2`。`timer_tick()` 更新 `ticks`，唤醒等待时钟的进程，并设置下一次定时中断。

- **用户态路径。** `usertrap()` 在返回用户态前，若中断类型为时钟中断，就调用 `yield()`。
- **内核态路径。** `kerneltrap()` 在收到时钟中断且当前 CPU 上有处于 `RUNNING` 状态的进程时，调用 `yield()`。

`yield()` 获取当前进程的锁，将其状态改回 `RUNNABLE`，再调用 `sched()` 把 CPU 交还给调度器。

## 4. 阻塞与唤醒

`sleep(chan, lk)` 在持有进程锁时记录等待通道，将状态改为 `SLEEPING`，再调用 `sched()`。事件发生时，`wakeup(chan)` 扫描进程表，将处于 `SLEEPING` 且等待通道匹配的进程改回 `RUNNABLE`。进程再次被调度选中后，从 `sleep()` 中挂起的位置继续执行。

```
RUNNING → sleep(chan, lk) → SLEEPING
        → wakeup(chan) → RUNNABLE → scheduler() 选中 → RUNNING
```

接入 MFQ 就绪队列时，还需覆盖 `userinit()`、`fork()`、`yield()`、`wakeup1()` 和 `kill()` 中转为 `RUNNABLE` 的路径。唤醒晋升按原因处理，定时唤醒、等待子进程退出和 `kill()` 唤醒应与设备 I/O 唤醒区分。

## 5. MFQ 与 Aging 试跑参数

| 队列 | 优先级 | 时间片 |
| --- | --- | --- |
| `Q0` | 最高 | 1 tick |
| `Q1` | 次高 | 2 ticks |
| `Q2` | 次低 | 4 ticks |
| `Q3` | 最低 | 8 ticks |

**Aging 阈值暂定为 32 ticks。** 仅计算进程处于 `RUNNABLE` 状态、在就绪队列中等待 CPU 的时间。低优先级进程达到阈值后向上晋升一级。

时间片和 Aging 阈值均为联调初值，后续根据 QEMU 试跑结果调整。

## 6. Nice 接口与参数依据

用户态调用 `nice(value)` 设置当前进程的绝对 nice 值。参数范围为
`-20` 到 `19`，成功返回 `0`，越界返回 `-1`，原值保留。
初始值为 `0`。子进程继承父进程的基础 nice 值，`exec()` 保留该值。

| Nice 值 | MFQ 初始队列 |
| --- | --- |
| -20～0 | Q0 |
| 1～6 | Q1 |
| 7～13 | Q2 |
| 14～19 | Q3 |

负值和默认值共用最高级 Q0，正值划成三个接近等宽的区间。MFQ 模式下修改
nice 会按映射重设当前进程的队列和剩余时间片，并排到该队列尾部。
动态降级、唤醒晋升和 Aging 继续按各自规则运行。RR 模式接受并继承
nice 值，选取策略仍使用 RR。该接口用于实验，未限制普通进程提升优先级。

时间片采用 1、2、4、8 ticks，让高队列任务更快交出 CPU，低队列长任务可以
连续运行更久以减少切换。Aging 的 32 个定时器间隔相当于四个 Q3 时间片，
给正常轮转留出余量。实现用硬件计时器衡量就绪等待，在选取进程前检查低队列
队首。这些数值是本项目的实验初值，最终效果以对照数据为准。

## 7. Nice 验收

以 `make run scheduler=mfq mfq_trace=1 CPUS=1` 启动，运行
`mfqtest nice`。测试检查合法值及越界返回值。按子进程 PID 对照
`mfq fork`、首次 `mfq run` 和测试打印的 `expected=Qn`，
核对初始入队和首次运行级别。另运行 `mfqtest wake`、
`mfqtest aging` 和 `usertests preempt` 做回归。
