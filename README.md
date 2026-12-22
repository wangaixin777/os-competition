# OS2026-MFQ-VR：基于 vruntime 的加权多级反馈队列调度器

## 项目基本信息

| 项目 | 内容 |
| --- | --- |
| GitLab 项目名 | `OS2026-MFQ-VR` |
| 项目名称 | MFQ-VR：基于 vruntime 的加权多级反馈队列调度器 |
| 选题方向 | 2026“101”计划操作系统基础训练营 Lab3 / 进程管理与调度 |
| 完整题目名称 | 基于 vruntime 的加权多级反馈队列调度器——面向 xv6-riscv 的机制与策略分离调度实验 |
| 高校名称 | 上海电力大学 |
| 队伍 ID | T2026102569912738 |
| 队伍名 | 我与发际线作对 |
| 指导教师 | 徐曼 |
| 仓库地址 | https://gitlab.eduxiji.net/T2026102569912738/project3331746-420429.git |
| 冻结版本 | v1.1（标签 `v1.1`；源码冻结 `5fe96b9`，交付修复 `ab12478`，五轮实验采集 `50a706f`，见 [v1.1 版本冻结说明](docs/release/v1.1%20版本冻结说明.md)） |

**题目内容**：本实验源自 2026“101”计划操作系统基础训练营 Lab3 实验。在 xv6-riscv 原生 Lab3 调度实验基础上，构建机制与策略分离的可插拔调度框架，提供 RR 基线调度与四级 MFQ（多级反馈队列）两套策略；在 MFQ 中实现时间片降级、Aging 晋升、I/O 唤醒晋升、基于虚拟运行时间 `vruntime` 的权重 Nice、主动 `yield()` 防让出操控与队列/预约表不变量自检，并配套 `mfqtest`、`schedbench`、`statcollect` 与自动化日志解析工具完成功能、性能和可靠性验证。

基于 xv6-riscv 的调度模块实验与比赛工程：保留并扩展原生 Lab3 的机制与策略分离思路，在同一套内核机制上提供 RR 与 MFQ 两套可切换调度策略，并在 MFQ 中实现四级反馈队列、Aging 晋升、I/O 唤醒晋升、基于虚拟运行时间 `vruntime` 的权重 Nice、主动让出防操控、可选队列不变量自检，以及进程级 / 队列级调度统计导出。

## 小组分工

| 姓名 | 角色 | 负责工作 |
| --- | --- | --- |
| 王莲莹 | 工程与集成 | 项目基线、双模式构建与干净检出核对、README 与复现指南定稿、版本冻结与标签、Git 提交记录汇总、双工程打包与交付收口 |
| 王艾昕 | 算法与实验 | MFQ、Aging、权重 Nice、防主动让出操控、队列不变量自检及实验指导书编写与修订 |
| 刘颜颜 | 测试与验收 | 调度统计、负载测试、性能分析、实验数据归档与可视化、最终运行验收 |
| 徐曼 | 指导教师 | 项目总体指导与审核 |

## 文档导航

- **赛题实验指导书**：[Lab3 调度模块实验指导书.docx](docs/release/Lab3%20调度模块实验指导书.docx)（本赛题实验原理、实现指导、测试方法与预期输出）
- **版本与提交材料**：[v1.1 版本冻结说明](docs/release/v1.1%20版本冻结说明.md)、[工程整理与交付说明](docs/release/工程整理与交付说明.md)、[Git 提交记录汇总](docs/release/Git提交记录汇总.md)、[干净检出双模式复现核对报告](docs/release/干净检出双模式复现核对报告.md)、[队伍 AI 辅助使用记录](docs/release/队伍AI辅助使用记录.md)、[最终运行验收报告](docs/experiment/metrics_extension/acceptance_v1.1_459c03a/最终运行验收报告.md)
- **设计文档总览**：[docs/design/](docs/design/)（接口、MFQ 参数、权重 `vruntime`、PCB/锁顺序与 `leave` 钩子）
- **实验结果与数据**：[正式实验报告](docs/experiment/正式实验报告.md)、[实验结果汇总表](docs/experiment/实验结果汇总表.md)、[v1.1 五轮正式实验报告](docs/experiment/metrics_extension/formal_v1.1_50a706f/v1.1五轮正式实验报告.md)、[冻结版本与交付一致性核对](docs/experiment/metrics_extension/formal_v1.1_50a706f/冻结版本与交付一致性核对.md)、[防让出操控与高并发压力专项复核](docs/experiment/metrics_extension/yieldgame_stress_aa8af36/防让出操控与压力专项复核.md)、[最终运行验收报告](docs/experiment/metrics_extension/acceptance_v1.1_459c03a/最终运行验收报告.md)
- **复现与环境**：[实验复现操作指南](docs/release/实验复现操作指南.md)、[实验环境与构建配置说明](docs/release/实验环境与构建配置说明.md)、[环境依赖检查.sh](docs/release/环境依赖检查.sh)
- **回归与复核记录**：[防让出操控复核](docs/test/防让出操控复核.md)、[权重Nice-回归记录](docs/test/权重Nice-回归记录.md)、[权重Nice-份额复核](docs/test/权重Nice-份额复核.md)、[v1.1-RR-fs-run](docs/test/v1.1-RR-fs-run.txt)、[v1.1-MFQ-cpu2-check](docs/test/v1.1-MFQ-cpu2-check.txt)

## 项目简介

核心目标是在不改变进程状态机、上下文切换与锁机制的前提下，将调度算法做成可插拔的策略模块：

- **机制与策略分离**：[`kernel/proc.c`](kernel/proc.c) 只保留通用进程机制与 `sched_ops` 调用，不再出现具体算法分支；策略通过 [`kernel/include/sched.h`](kernel/include/sched.h) 中的统一接口注册。
- **RR 基线调度**：[`kernel/sched_rr.c`](kernel/sched_rr.c) 复现原生轮转调度，作为回归基线；`schedtest` 中原教学占位接口行为保持不变。
- **MFQ 多级反馈队列**：[`kernel/sched_mfq.c`](kernel/sched_mfq.c) 实现 Q0~Q3 四级队列，时间片 1 / 2 / 4 / 8 tick；时间片耗尽降级；队列等待 32 tick 触发 Aging 晋升；真实 I/O 唤醒晋升一级。
- **权重 Nice / vruntime**：同级队列按最小加权 `vruntime` 选择；按 `round(1024 × 1.25^(-nice))` 权重结算实际 CPU 时间；新进程以目标级基准初始化，跨级迁移保留完整 `vruntime`，阻塞唤醒限制睡眠信用，避免长期休眠后抢占或饿死。
- **主动让出防操控**：`sched_ops.leave` 区分主动 `yield()` 与阻塞 `sleep()`；主动让出按实际运行周期扣除 `mfq_budget`，累计耗尽才降级，避免反复让出保留高队列资格。新增 `SYS_yield`（32）用户接口。
- **可观测性与自检**：`nice` 调整优先级，`sched_stat` 导出 `CSTAT` 进程统计与 `QUEUE,Q0..Q3` 队列快照；`mfq_trace=1` 输出调度跟踪，`mfq_check=1` 开启队列/预约表不变量自检。
- **测试与压测程序**：`mfqtest`（基础并发 / `nice` / `wake` / `aging` / `mixed` / `share`）、`schedbench`（`cpu/io/mixed/fair/weight/yieldgame/stat` 统一基准入口）、`schedtest`、`statcollect`、`loadtest` 等。

程序设计细节与接口约定见 [docs/design/](docs/design/)：

- [01-调度器抽象层设计说明.md](docs/design/01-调度器抽象层设计说明.md)：抽象层结构与文件职责
- [02-调度抽象层接口对齐说明.md](docs/design/02-调度抽象层接口对齐说明.md)：接口与双实现对齐状态
- [03-编译启动与模式切换说明.md](docs/design/03-编译启动与模式切换说明.md)：模式切换与启动行为
- [04-MFQ 核心参数冻结说明.md](docs/design/04-MFQ%20核心参数冻结说明.md)：队列、时间片、Aging、Nice 参数
- [05-权重Nice与vruntime设计草案.md](docs/design/05-权重Nice与vruntime设计草案.md)：权重 Nice 设计
- [06-调度接口冻结说明.md](docs/design/06-调度接口冻结说明.md)：`sched_ops` 冻结契约、调用上下文与锁规则
- [07-PCB字段与锁顺序复核.md](docs/design/07-PCB字段与锁顺序复核.md)：PCB 字段、锁顺序与权重 Nice 复核
- [08-让出与阻塞区分钩子设计.md](docs/design/08-让出与阻塞区分钩子设计.md)：`leave` 钩子、`yield` 系统调用与防让出操控契约
- [09-冻结版算法设计与局限性](docs/design/09-冻结版算法设计与局限性.md)：v1.1 算法设计、创新点与局限性

## 实验创新点

1. **机制与策略分离的可对照实验框架**：将入队、选取、时钟与离开 CPU 的操作统一到 `sched_ops` 接口，在同一套进程机制下通过编译开关切换 RR 基线与 MFQ，保留原教学占位接口行为，便于对同一负载与同一 PID 做策略对照。
2. **多级反馈与权重份额分层处理**：I/O 唤醒晋升、时间片降级与 Aging 决定进程所在的队列层级；同级按加权 `vruntime` 选择，权重按 `round(1024 × 1.25^(-nice))` 结算；跨级迁移保留完整 `vruntime`，配合单调基准与睡眠信用上限约束新进程初始值与长时间睡眠后的优先机会。
3. **Aging 与权重公平兼容**：Aging 仅晋升等待达到 32 tick 且同级队列及运行预约表中均无更小 `vruntime` 的进程，避免把按权重正常等待的低权重进程错误抬升，保持权重份额。
4. **主动让出防操控**：通过 `sched_ops.leave` 区分主动 `yield()` 与阻塞 `sleep()`，并新增 `yield()`/`SYS_yield`（32）；主动让出按实际运行时间累计扣减 `mfq_budget`，未耗尽预算结转下次，累计耗尽才降级，防止频繁让出保留高优先级队列资格；真实阻塞唤醒保留晋升与睡眠信用限制。
5. **可观测、可自检、可复算**：`sched_stat`/`statcollect` 导出 `CSTAT` 与队列快照，`mfq_trace`/`mfq_check` 可按需开关；`mfqtest`、`schedbench` 与日志解析/可视化脚本形成完整验收链；v1.1 冻结版 55 项五轮正式实验（615 条 worker）已独立复算并归档，覆盖权重份额（实测约 8.57:1，理论 9.31:1）、防让出（让出者平均约 45.78%）、同权公平与接近进程表上限的队列自检压力验证。

## 系统逻辑图

```mermaid
flowchart TD
    subgraph USER["用户态程序 (xv6-user)"]
        T1["mfqtest / schedbench / schedtest / statcollect / loadtest"]
        T2["系统调用: nice / sched_stat / yield / set_timeslice / set_priority"]
    end

    subgraph MECH["内核机制层 (kernel/proc.c, kernel/trap.c, kernel/sched.c)"]
        TRAP["trap.c: 时钟中断 -> sched_tick()"]
        RUN["proc.c: scheduler() 派发 / swtch 切换 / 统计与 account 结算"]
        YIELD["proc.c: yield_current() -> tick() / leave() -> 重新入队"]
        MAKE["proc.c: make_runnable() -> enqueue()"]
        SLEEP["proc.c: sleep()/wakeup()/wakeup_io()"]
        INIT["sched.c: scheduler_init() 编译期选择 current_scheduler"]
        OPS["sched_ops 统一接口: init / pick_next / enqueue / tick / leave / set_nice / wake_io / queue_stat / account"]
    end

    subgraph POLICY["调度策略层"]
        RR["sched_rr.c: 轮转基线"]
        MFQ["sched_mfq.c: Q0~Q3 + 时间片 + Aging + 唤醒晋升 + 权重 vruntime + 防让出预算"]
    end

    T1 --> T2 --> MECH
    TRAP --> YIELD
    YIELD --> RUN
    MAKE --> OPS
    SLEEP --> OPS
    RUN --> OPS
    INIT --> OPS
    OPS --> RR
    OPS --> MFQ
```

数据流说明：

1. **初始化**：`main()` 调用 `scheduler_init()`，`sched.c` 根据编译期 `scheduler` 选择 `rr_scheduler` 或 `mfq_scheduler`。
2. **时钟路径**：定时器中断进入 `trap.c` 调用 `sched_tick()` → `yield_current(1)` → 策略 `tick(p)` 按实际运行周期扣除 `mfq_budget`，耗尽则降级并重新入队；未耗尽时继续运行。
3. **主动让出与阻塞区分**：用户 `yield()` 调用 `SYS_yield` → `yield_current(0)` → 策略 `leave(p, SCHED_LEAVE_YIELD)` 按运行时间记账并保留剩余预算，然后 `make_runnable()` 重新入队；阻塞 `sleep()` 在置 `SLEEPING` 后调用 `leave(p, SCHED_LEAVE_BLOCK)`，由 `account()` 标记 `mfq_slept`，唤醒时按真实阻塞恢复信用。
4. **入队与选择**：进程进入 RUNNABLE 时统一走 `make_runnable()` → `enqueue()`；`scheduler()` 通过 `pick_next()` 取得下一个进程。MFQ 在 `mfq_lock` 内完成 Aging、同优先级最小 `vruntime` 选择与保序出队；开启 `mfq_check=1` 时在入队/结算/选择前后执行队列与预约表不变量检查。
5. **运行时间结算**：派发时记录 `run_start_time`；时钟滴答、主动让出与进程离开 CPU 时通过 `account()` 将实际运行周期按 nice 权重折算进 `vruntime`；`nice()` 变更前先按旧权重结算。
6. **统计导出**：`sched_stat` 从 `queue_stat()` 获取四级队列长度，并在进程退出时输出 `CSTAT` 与 CSV 快照。

## 构建与启动入口

### 环境依赖

- `riscv64-unknown-elf-gcc` / `binutils`（RISC-V 交叉工具链）
- GNU Make
- `qemu-system-riscv64`
- `mkfs.vfat`、`mount`（`make fs` 构建 FAT32 文件系统镜像，需要 `sudo` 权限）

### 常用命令

```bash
# 清理
make clean

# 编译 MFQ（默认 scheduler=mfq）
make build scheduler=mfq

# 开启 MFQ 跟踪日志与队列不变量自检
make build scheduler=mfq mfq_trace=1 mfq_check=1

# 编译 RR 基线
make build scheduler=rr

# 生成文件系统镜像（首次或更新用户程序后执行）
make fs

# 启动 QEMU（单核/双核；与跟踪开关保持一致）
make run CPUS=1 scheduler=mfq mfq_trace=1 mfq_check=1
make run CPUS=2 scheduler=mfq mfq_trace=1 mfq_check=1
```

构建产物为 `target/kernel`，用户程序位于 `xv6-user/_*`。切换调度器前请执行 `make clean`，并在 `make run` 时同样传入 `scheduler`、`mfq_trace`、`mfq_check`，避免命令行变量不一致导致重新编译出不同配置。

退出 QEMU：先按 `Ctrl+A`，松开后再按 `X`。

### 模式与全部可执行程序

镜像中除 xv6 自带命令外，还包含：

| 程序 | 用途 |
| --- | --- |
| `mfqtest` | 2 个 CPU 密集 worker 的基础并发回归 |
| `mfqtest nice` | `nice` 范围检查与 Q0~Q3 映射检查 |
| `mfqtest wake` | 真实阻塞唤醒晋升（`Q3 -> Q2`）与时间片重置 |
| `mfqtest aging` | 10 个 worker 等待 32 tick 的 Aging 晋升 |
| `mfqtest mixed` | 1 长 3 短混合负载 |
| `mfqtest share` | nice 0 与 nice 10 同为 CPU 密集时的权重份额（预期 `CSTAT cpu` 约 9.31:1） |
| `schedbench weight <nice_lo> <nice_hi> <ticks>` | 统一基准的权重份额场景，例如 `schedbench weight 0 10 1000` |
| `schedbench fair <workers> <ticks> [nice]` | 同 nice 多进程的 CPU 份额公平性 |
| `schedbench yieldgame [ticks]` | 同权进程对照：一个频繁主动 `yield()`，一个持续计算，验证防让出公平性 |
| `schedbench cpu/io/mixed/stat` | 统一基准的 CPU、IO、混合与统计导出场景 |
| `statcollect` | 打印 `QUEUE_LEN`、进程统计表与 `STAT RESULT` |
| `schedtest` | 原 Lab3 教学验收程序（`set_timeslice` / `set_priority` 为占位接口） |
| `loadtest` | 调度负载测试辅助程序 |

典型验证流程：

```text
make run CPUS=1 scheduler=mfq mfq_trace=1
-> / $ ls
-> / $ mfqtest nice
-> / $ mfqtest wake
-> / $ mfqtest aging
-> / $ mfqtest share
-> / $ mfqtest
-> / $ schedbench weight 0 10 1000
-> / $ schedbench fair 4 100
-> / $ schedbench yieldgame 300
-> / $ statcollect
```

`schedbench` 串口日志可交给 [`analyze_schedbench_logs.py`](docs/experiment/scripts/analyze_schedbench_logs.py) 解析出每个 worker 的 `cpu_share`；批量运行时也可使用 [`run_qemu.sh`](docs/experiment/scripts/run_qemu.sh) 配合完成标记自动退出 QEMU。

RR 基线：

```text
make run CPUS=1 scheduler=rr
-> / $ ls
-> / $ schedtest
```

## 目录结构

| 路径 | 说明 |
| --- | --- |
| [`kernel/include/sched.h`](kernel/include/sched.h) | 调度器统一接口 `struct sched_ops`、`sched_leave_reason`、`sched_tick()` 声明 |
| [`kernel/sched.c`](kernel/sched.c) | `current_scheduler` 定义、编译期模式选择与启动标识打印 |
| [`kernel/sched_rr.c`](kernel/sched_rr.c) | RR 轮转基线实现 |
| [`kernel/sched_mfq.c`](kernel/sched_mfq.c) | MFQ 与权重 Nice（队列、时间片预算、Aging、唤醒晋升、`vruntime`、睡眠信用、`mfq_leave` 防让出、`MFQ_CHECK` 不变量） |
| [`kernel/proc.c`](kernel/proc.c) | 进程状态机、调度主循环、`yield_current/sched_tick/setnice`、`leave` 调用点、统计与 `account` 结算 |
| [`kernel/trap.c`](kernel/trap.c) | 时钟中断入口，接入 `sched_tick()` |
| [`kernel/sysproc.c`](kernel/sysproc.c) / [`kernel/syscall.c`](kernel/syscall.c) | `nice`、`sched_stat`、`yield` 等系统调用实现、注册与参数校验 |
| [`kernel/include/proc.h`](kernel/include/proc.h) | PCB 字段（统计、调度、`mfq_budget`、`vruntime` 相关字段） |
| [`xv6-user/mfqtest.c`](xv6-user/mfqtest.c) | MFQ 专项与权重份额测试 |
| [`xv6-user/schedbench.c`](xv6-user/schedbench.c) | 统一调度基准入口（cpu/io/mixed/fair/weight/yieldgame/stat） |
| [`xv6-user/statcollect.c`](xv6-user/statcollect.c) | 调度统计输出工具 |
| [`docs/design/`](docs/design/) | 调度器设计、接口冻结、PCB/锁复核与 `leave` 钩子契约文档 |
| [`docs/experiment/scripts/`](docs/experiment/scripts/) | `schedbench` 日志解析脚本与 QEMU 运行助手 |
| [`docs/test/`](docs/test/) | 构建日志、双模式/权重/防让出回归记录与完成检查 |
| [`Makefile`](Makefile) | 构建、模式切换、调试开关、文件系统镜像与 QEMU 启动入口 |

## 系统调用

| 调用 | 说明 |
| --- | --- |
| `nice(int value)` | 设置当前进程基础 nice 值，合法区间 `[-20, 19]`；MFQ 下映射到初始队列并参与权重计算；RR 下返回 -1 |
| `sched_stat(char *buf, int maxlen)` | 导出调度统计 CSV 文本，含四级队列长度、进程统计行与汇总行；RR 下返回 -1 |
| `yield()` | 主动让出 CPU，返回 0；MFQ 下经 `leave(SCHED_LEAVE_YIELD)` 按实际运行时间扣除预算，RR 下走普通重新入队 |
| `set_timeslice` / `set_priority` | 原 Lab3 教学占位接口，不参与 MFQ 验收 |

## 验证文档

- 双模式编译与启动回归记录：[双模式回归记录](docs/test/双模式回归记录.md)
- 双模式编译日志：[双模式编译-mfq](docs/test/双模式编译-mfq.txt)、[双模式编译-rr](docs/test/双模式编译-rr.txt)
- 双模式运行日志：[运行-mfq](docs/test/运行-mfq.txt)、[运行-rr](docs/test/运行-rr.txt)
- 权重 Nice 编译日志：[权重Nice-编译-mfq](docs/test/权重Nice-编译-mfq.txt)、[权重Nice-编译-rr](docs/test/权重Nice-编译-rr.txt)
- 权重 Nice 专项回归：[权重Nice-回归记录](docs/test/权重Nice-回归记录.md)
- 防让出操控/队列不变量复核：[防让出操控复核](docs/test/防让出操控复核.md)（含 `CPUS=1/2` 配置日志）
- v1.1 `make fs` 与 QEMU 实跑日志：[v1.1-RR-fs-run](docs/test/v1.1-RR-fs-run.txt)、[v1.1-MFQ-cpu2-check](docs/test/v1.1-MFQ-cpu2-check.txt)
- 最终运行验收：[最终运行验收报告](docs/experiment/metrics_extension/acceptance_v1.1_459c03a/最终运行验收报告.md)
- 历史正式实验数据与报告：[docs/experiment/](docs/experiment/)、[docs/release/](docs/release/)

## 开发日志

按里程碑整理（不含具体日期，提交号对应线上 Git 历史；完整列表见 [Git 提交记录汇总](docs/release/Git提交记录汇总.md)）：

| 阶段 | 代表提交 | 完成内容 |
| --- | --- | --- |
| 基线梳理 | `a40a2c0`、`0d47e5c`、`08511d4` | 原生 Lab3 基线代码入库，梳理 RR 调度流程并记录 MFQ 初始参数 |
| MFQ 基础能力 | `0c98296`、`04b003d`、`08bc635` | 四级 FIFO、时间片降级、阻塞唤醒晋升、Aging、Nice 映射与专项用例 |
| 调度抽象层 | `a057f54`、`9a4b62b`、`bb75a20` | `sched_ops` 统一接口，RR/MFQ 编译期切换，机制与策略分离 |
| 统计与基准 | `e51d535`、`62fa65f`、`cab600e`、`7ef7dba` | `sched_stat`、`statcollect`、`schedbench` 与日志解析/指标脚本 |
| v1.0 冻结 | `eb73361`、`1600a05` | v1.0-stable 冻结，正式三轮实验、数据归档与复现指南 |
| 权重 Nice 与 `vruntime` | `e408007`、`23dedff`、`6c973db`、`49da056` | 权重 Nice、跨级保留 `vruntime`、同级最小 `vruntime` 与睡眠信用限制 |
| 防让出操控与自检 | `21a9b1c`、`c5b0ef3`、`33b87c9`、`16eda4a`、`3d3a13f` | `leave` 钩子区分 `yield`/阻塞，主动让出预算累计，`MFQ_CHECK` 队列不变量自检，`SYS_yield` |
| 交付与专项验证 | `a4a5767`、`d47514c`、`b64200f`、`41df683`、`5fe96b9` | 赛题实验指导书、防让出操控/压力专项复核、双工程交付说明与 v1.1 冻结材料 |
| v1.1 交付冻结 | `ab12478`、`6ca39f6`、`50a706f`、`517a294`、`5377433`、`8386305`、`601e458` | [`Makefile`](Makefile) 的 [`README.md`](README.md) 修复、算法创新/局限定稿、AI 辅助使用记录、v1.1 五轮正式实验（55 项/615 worker）、复算图表与版本一致性核对 |
| v1.1 验收与实跑归档 | `9151b51`、`3f26ffe`、`a70fbc2`、`20f0fc6` | AI 辅助使用记录归档、`make fs`/`CPUS=2` 自检日志归档、最终运行验收与可复算材料 |
| 交付文档收口 | `47b1c0b`、`6e57e44`、`41377e9`、`1c9ff7d` | 指导书与题目工程对齐、文档职能表述与文件命名规范、三份 AI 记录合并为队伍 AI 辅助使用记录、README 小组分工与双工程交付包刷新 |
| 最终交付整理 | `bcaddf3`、`f0280a0`、`a70d016`、`0cd5756` | 更新最终交付说明与提交汇总、验收报告去日期命名、指导书纳入参考包、两套交付压缩包纳入仓库 |

## 参考文档

- **训练营与实验**：[2026“101”计划操作系统基础训练营 Lab3 实验（`main-baseline` 分支，含原实验代码与指导书）](https://gitlab.eduxiji.net/T2026102569912738/project3331746-420429/-/tree/main-baseline)、[Lab3 调度模块实验指导书](docs/release/Lab3%20调度模块实验指导书.docx)
- **xv6-riscv**：[MIT xv6-riscv 源码仓库](https://github.com/mit-pdos/xv6-riscv)、[MIT 6.1810 课程与 xv6 教材页面](https://pdos.csail.mit.edu/6.1810/)
- **RISC-V**：[RISC-V 指令集规范](https://riscv.org/technical/specifications/)
- **Linux 调度资料**：[CFS 调度器设计文档](https://docs.kernel.org/scheduler/sched-design-CFS.html)、[EEVDF 调度器文档](https://docs.kernel.org/scheduler/sched-eevdf.html)
- **项目内部设计与验证**：[调度器抽象层设计](docs/design/01-调度器抽象层设计说明.md)、[MFQ 核心参数冻结说明](docs/design/04-MFQ%20核心参数冻结说明.md)、[调度接口冻结说明](docs/design/06-调度接口冻结说明.md)、[PCB 字段与锁顺序复核](docs/design/07-PCB字段与锁顺序复核.md)、[让出与阻塞区分钩子设计](docs/design/08-让出与阻塞区分钩子设计.md)

## 已知边界

- 防让出操控目前只覆盖显式 `yield()`；短时间 `sleep()` 仍会在 `mfq_account` 中标记 `mfq_slept` 并按阻塞唤醒给予信用，后续可作为扩展改进项。
- `mfq_check=1` 只用于正确性验证，会带来额外遍历开销，性能数据采集应保持 `mfq_check=0`。
- `CPUS=2` 配置下由王莲莹补测的用例与队列自检通过、无异常，但日志仅有单一 Boot HART `init done`（历史为 hart 0，本次为 hart 1），未证明两个 hart 均进入调度器；团队决定不改启动路径，真实双核并发保留为已知边界，见 [防让出操控与高并发压力专项复核](docs/experiment/metrics_extension/yieldgame_stress_aa8af36/防让出操控与压力专项复核.md)、[v1.1-MFQ-cpu2-check](docs/test/v1.1-MFQ-cpu2-check.txt) 与 [最终运行验收报告](docs/experiment/metrics_extension/acceptance_v1.1_459c03a/最终运行验收报告.md)。
- `set_timeslice` / `set_priority` 仍为原 Lab3 教学占位接口。
