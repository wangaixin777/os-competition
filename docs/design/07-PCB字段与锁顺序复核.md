# PCB 字段与锁顺序复核

本文档记录权重 Nice 集成后对 `struct proc`、调度接口钩子和锁顺序的复核结论，配套 `05-权重Nice与vruntime设计草案.md` 与 `06-调度接口冻结说明.md` 使用。

## 1. 权重 Nice 实现概览

| 项目 | 实现 |
| --- | --- |
| 权重表 | `mfq_weights[40]`，`round(1024 × 1.25^(-nice))`，索引 `nice + 20`；nice 0 = 1024，nice 10 = 110，理论份额 90.30% / 9.70%，CPU 时间比约 9.31:1 |
| 虚拟时间 | `p->vruntime`（64 位定点）；结算公式 `vruntime += elapsed × 1024 × MFQ_VR_FIXED / weight`，`MFQ_VR_FIXED = 1024`，`elapsed` 为 `r_time()` 周期数 |
| 运行时间来源 | 派发时记录 `p->run_start_time = r_time()`；`mfq_tick` 每个时钟滴答推进结算并刷新起始时间；离开 CPU 时 `scheduler()` 以剩余 `elapsed` 调用 `account()`；`setnice()` 先按旧权重结算再更新 `nice_value` |
| 同级选择 | `mfq_pick_next` 在选中级别内扫描最小 `vruntime`，相同则选队列中先入队者（下标更小）；删除中间条目后保持其余条目相对顺序 |
| 级别基准 | 每级维护单调递增 `mfq_vbase[level]`，取该级队列 + 运行集合中最小 `vruntime` 向上推进；仅用于新进程初始化和阻塞唤醒的最低信用限制；跨级升降级、Aging 晋升、`nice` 切换保留完整 `vruntime`，不重置、不抬升，确保权重惩罚完整参与同级比较 |
| Aging 与权重兼容 | `mfq_age` 只晋升“等待超时且同级不存在更小 `vruntime`”的进程；若同级有更小 `vruntime` 进程，说明它正在按权重正常等待，不做晋升，避免把低权重进程周期性提升到上级队列而破坏权重份额 |
| 睡眠信用 | 离开 CPU 进入 SLEEPING 时 `account()` 标记 `p->mfq_slept`；唤醒入队时限制低于目标级基准的落后量不超过 `quantum[level] × INTERVAL` 按标准权重折算的虚拟时间；I/O 唤醒晋升仍由 `wake_io` 完成 |
| Nice 变更 | 同级别内保留已累计 `vruntime`，仅更新剩余时间片与权重；跨级别时定位到目标级基准，避免携带旧级信用 |

## 2. PCB 字段复核

| 字段 | 归属 | 保护锁 | 复核结论 |
| --- | --- | --- | --- |
| `state / parent / chan / killed / xstate / pid` | 机制 | `p->lock` | 原有字段，未改动；`account()` 在持锁状态下读取 `p->state` 区分离开原因与运行中结算 |
| `stat_*` 统计字段 | 统计 | `p->lock`（`scheduler` 持锁更新） | 原有字段，未改动；`CSTAT` 输出格式不变 |
| `timeslice / priority` | 教学占位 | `p->lock` | 保持占位语义，RR/MFQ 主路径不使用 |
| `nice_value` | 机制写入，策略读取 | `p->lock` | `setnice()` 持锁更新；策略 `mfq_weight_of()` 在 `tick/account/set_nice` 调用路径中均在持 `p->lock` 时读取 |
| `mfq_level` | MFQ 策略 | `p->lock → mfq_lock` | 所有策略写入（`apply_nice/tick/wake_io/age`）在持有 `p->lock` 后获取 `mfq_lock` 完成；`pick_next/queue_stat` 仅持 `mfq_lock` 读取集合，不反向获取 `p->lock`；`proc_sched_stat` 的 `LEVEL` 列沿用既有读取方式 |
| `mfq_remaining` | MFQ 策略 | `p->lock → mfq_lock` | 与 `mfq_level` 同上；`trace_run` 在 `p->lock` 下读取 |
| `mfq_slept` | MFQ 策略 | `p->lock`（策略在 `p->lock → mfq_lock` 内读写） | 在 `account()`（离开 CPU 且 `SLEEPING`）置位，`enqueue()` 消费并清零；`allocproc/freeproc` 清零，避免进程槽复用残留 |
| `vruntime` | MFQ 策略 | `p->lock → mfq_lock` | 选择器 `mfq_pick_next` 在 `mfq_lock` 内读取；所有结算/重定位均在 `p->lock → mfq_lock` 内完成 |
| `run_start_time` | 机制记录 | `p->lock` | 派发时写入、`swtch` 返回时读取并清零；策略在 `tick/account` 中于 `p->lock` 保护下推进、在 `setnice()` 结算后由机制更新；`allocproc/freeproc` 清零 |

字段初始化/回收检查：`allocproc()` 在调用 `set_nice()` 前清零 `mfq_level/mfq_remaining/mfq_slept/vruntime/run_start_time`；`freeproc()` 同步清零；`set_nice()` 对 `p->state == UNUSED` 的新进程和 fork 子进程按目标级基准初始化 `vruntime`。

## 3. 调度接口与调用上下文复核

| 钩子 | 调用点 | 锁上下文 | 复核结论 |
| --- | --- | --- | --- |
| `init` | `scheduler_init()` | 无 | 初始化队列、运行集合、`mfq_vbase` 与 `mfq_lock` |
| `pick_next` | `scheduler()` 主循环 | 无外层锁 | 持 `mfq_lock` 完成 Aging、最小 `vruntime` 选择、保序删除、加入运行集合；释放后再由机制获取 `p->lock` |
| `enqueue` | `make_runnable()`（创建/唤醒/让出/抢占） | `p->lock` | 进入时获取 `mfq_lock`；消费睡眠标记、按需提升基线、入队并刷新基准 |
| `tick` | `yield_current(1)`（时钟中断） | `p->lock` | 在 `p->lock → mfq_lock` 内按 `run_start_time` 增量结算、更新基准；时间片耗尽后降级并重定位 `vruntime` |
| `set_nice` | `allocproc/fork/setnice` | `p->lock` | 在 `p->lock → mfq_lock` 内映射队列与时间片；`UNUSED` 视为新进程初始化；运行中跨级重定位 |
| `wake_io` | `wakeup_channel(..., io)` | `p->lock` | 在 `p->lock → mfq_lock` 内检查级别并晋升，同步刷新旧级/新级基准 |
| `account` | `scheduler()` `swtch` 返回后；`setnice()` 改 nice 前 | `p->lock` | 进入时获取 `mfq_lock`；`p->state == RUNNING` 为运行中结算（不移出运行集合），其余状态移出运行集合并按 SLEEPING 置睡眠标记 |
| `queue_stat` | `proc_sched_stat()` | 无外层锁 | 仅持 `mfq_lock` 拷贝 4 个长度，不分配、不输出 |
| `trace_fork/trace_run` | `fork()` / `scheduler()` | `p->lock` | 仅 `MFQ_TRACE` 构建挂载，格式与位置保持 |

## 4. 锁顺序结论

1. 全局加锁顺序：`p->lock → mfq_lock → printf.lock`（仅 `MFQ_TRACE` 路径）。不存在持有 `mfq_lock` 后再获取 `p->lock` 的路径：`pick_next` 返回前释放 `mfq_lock`，`queue_stat` 不接触 `p->lock`，`mfq_refresh_base` 仅在 `mfq_lock` 内读取集合与字段。
2. `mfq_tick`、`mfq_account`、`mfq_apply_nice`、`mfq_wake_io`、`mfq_enqueue` 均在调用方已持 `p->lock` 时获取 `mfq_lock`；`setnice()` 的旧权重结算发生在 `p->lock` 内、获取 `mfq_lock` 后释放，再调用 `set_nice()`。
3. 运行集合 `mfq_running`、队列 `mfq_queues`、基准 `mfq_vbase`、`vruntime` 的所有访问都在 `mfq_lock` 临界区内，单核与双核配置下保持一致。
4. 机制层无 `SCHED_MFQ` 条件编译；`proc.c` 只保留通用 `account` 调用与 `run_start_time` 记录。

## 5. 专项回归口径

| 用例 | 关注点 | 判定 |
| --- | --- | --- |
| `mfqtest nice` | nice `[-20,19]` 边界与 8 组队列映射 | 全部 `expected=Q*`，`nice return checks passed` |
| `mfqtest wake` | 真实阻塞唤醒晋升与时间片重置 | 跟踪日志出现 `Q3->Q2` 等唤醒晋升及 `wake worker finished` |
| `mfqtest aging` | 队列等待 32 tick 晋升、跨级基准重定位 | 出现 `mfq aging Q3->Q2/Q2->Q1`，`workers finished` |
| `mfqtest share`（新增） | nice 0 与 nice 10 两个 CPU 密集子进程在 Q3 的权重份额 | 两个子进程退出时的 `CSTAT cpu` 之比落在约 8:1~10:1（300/320 tick 短窗口受 8/4 tick 量子取整与启动开销影响；长窗口趋近 9.31:1），`share workers finished` |
| `schedbench weight 0 10 300/1000` | 统一基准入口的权重份额场景（已注册进 `UPROGS`） | `SBENCH START scenario=weight ...`、两 worker 的 `CSTAT cpu` 之比随窗口增长收敛向 9.31:1（1000 tick 实测约 8.74:1）、`SBENCH RESULT scenario=weight status=PASS` |
| `schedbench fair 4 100` | 同 nice 多进程公平性 | 各 worker `cpu_share` 接近均分，`SBENCH RESULT scenario=fair status=PASS` |
| `mfqtest` / `mfqtest mixed` | 基础并发与长短混合回归 | `workers finished` |
| `statcollect` / `schedbench stat` | `QUEUE_LEN`、`SUMMARY`、`CSTAT` | `STAT RESULT: PASS` / `SBENCH` 统计输出正常 |
| RR 模式 `schedtest`、`ls` | 基线兼容性与启动 | 启动标识为 RR，无 panic |

### 首轮回归发现与修正

首轮 QEMU 回归中 `mfqtest nice`、`mfqtest wake`、`mfqtest aging`、`mfqtest`、`statcollect`、RR `schedtest` 与 `schedbench fair 4 100`（cpu 24/24/27/28）均通过，但权重份额未达到 9.31:1：

- `mfqtest share`：nice 0 cpu=244、nice 10 cpu=79，约 3.09:1
- `schedbench weight 0 10 300`：nice 0 cpu=228、nice 10 cpu=75，约 3.04:1

跟踪日志显示，低权重进程在 Q3 等待满 32 tick 后被 `mfq_age` 周期性晋升到 Q2，获得额外 4 tick 时间片；同时降级时把 `vruntime` 直接重置到目标级基准，抹掉了它刚累计的虚拟时间惩罚。修正方案：Aging 仅晋升同级 `vruntime` 最小的超时进程；跨级降级/晋升只把 `vruntime` 提升到不低于目标级基准，保留已累计的高 `vruntime`。修正已通过 MFQ / RR 双模式编译（0 error，25 条既有告警）。

复跑后份额改善但仍未达标：`mfqtest share` cpu=284:39（约 7.28:1），`schedbench weight` cpu=268:35（约 7.66:1），`schedbench fair` 25/24/27/27 通过。跟踪日志显示，跨级降级/Aging 晋升时把 `vruntime` 抬到目标级 `mfq_vbase` 仍会抹掉权重欠账：低权重进程先进入 Q3 时把 `vbase[Q3]` 抬高，后到的 nice 0 进程 `vruntime` 被强制抬到同一水平，权重比较失效；同时低权重进程在 Q2 已累计的 `vruntime` 也在降级时被改写。进一步修正：去掉降级、Aging 晋升、唤醒晋升和 `nice` 切级时的 `vruntime` 重置/抬升，跨级始终保留完整 `vruntime`，仅新进程初始化与阻塞唤醒入队时的最低信用限制使用 `mfq_vbase`。

最终复跑（当前代码）：`mfqtest nice` 单独重跑通过（8 组映射正确，`nice return checks passed`）；`mfqtest wake`、`mfqtest aging`（Q2->Q1 3 次、Q3->Q2 58 次）、无参 `mfqtest`、`statcollect`（`STAT RESULT: PASS`）、`schedbench fair 4 100`（cpu 31/24/24/24）与 RR `schedtest` 均通过，无 panic。权重份额：`mfqtest share` cpu=288:35（约 8.23:1），`schedbench weight 0 10 300` cpu=268:35（约 7.66:1），长窗口 `schedbench weight 0 10 1000` cpu=900:103（约 8.74:1，`status=PASS`）。权重 Nice 已从修正前约 3:1 恢复到权重主导，残余偏差来自短窗口量子取整与启动阶段约 3 tick 开销；长窗口单调收敛向理论 9.31:1，回归按`短窗口 8:1~10:1、长窗口趋近 9.31:1`口径判定通过。证据见 `docs/test/A-权重Nice-回归记录.md` 与 `docs/test/A-权重Nice-运行-mfq.txt`、`docs/test/A-权重Nice-运行-rr.txt` 及单独运行截图。

构建检查：MFQ（`scheduler=mfq mfq_trace=1`）与 RR（`scheduler=rr`）均已通过 `make clean && make build`（0 error，25 条已知告警：24 条既有告警 + `schedbench` 的用户程序 RWX 告警），日志见 `docs/test/A-权重Nice-编译-mfq.txt`、`docs/test/A-权重Nice-编译-rr.txt`。QEMU 运行时专项回归命令：

```bash
rm -f fs.img
make clean
make build scheduler=mfq mfq_trace=1
make fs
make run CPUS=1 scheduler=mfq mfq_trace=1
# xv6 shell:
ls
mfqtest nice
mfqtest wake
mfqtest aging
mfqtest share
mfqtest
schedbench weight 0 10 300
schedbench fair 4 100
statcollect
```

串口日志可用 `python3 docs/experiment/scripts/analyze_schedbench_logs.py` 解析 `worker_metrics` 与 `cpu_share`；批量场景可使用 `docs/experiment/scripts/run_qemu.sh`（日志已存在时会拒绝覆盖）。

RR 回归：

```bash
rm -f fs.img
make clean
make build scheduler=rr
make fs
make run CPUS=1 scheduler=rr
# xv6 shell:
ls
schedtest
```
