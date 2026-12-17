# xv6-riscv 调度算法实验：RR / MFQ / 权重 Nice

基于 xv6-riscv 的调度模块实验与比赛工程：保留并扩展原生 Lab3 的机制与策略分离思路，在同一套内核机制上提供 RR 与 MFQ 两套可切换调度策略，并在 MFQ 中实现四级反馈队列、Aging 晋升、I/O 唤醒晋升、基于虚拟运行时间 `vruntime` 的权重 Nice，以及进程级 / 队列级调度统计导出。

## 项目简介

核心目标是在不改变进程状态机、上下文切换与锁机制的前提下，将调度算法做成可插拔的策略模块：

- **机制与策略分离**：`kernel/proc.c` 只保留通用进程机制与 `sched_ops` 调用，不再出现具体算法分支；策略通过 `kernel/include/sched.h` 中的统一接口注册。
- **RR 基线调度**：`kernel/sched_rr.c` 复现原生轮转调度，作为回归基线；`schedtest` 中原教学占位接口行为保持不变。
- **MFQ 多级反馈队列**：`kernel/sched_mfq.c` 实现 Q0~Q3 四级队列，时间片 1 / 2 / 4 / 8 tick；时间片耗尽降级；队列等待 32 tick 触发 Aging 晋升；真实 I/O 唤醒晋升一级。
- **权重 Nice / vruntime**：同级队列按最小加权 `vruntime` 选择；按 `round(1024 × 1.25^(-nice))` 权重结算实际 CPU 时间；新进程与跨级迁移定位到目标级基准；阻塞唤醒限制睡眠信用，避免长期休眠后抢占或饿死。
- **调度统计导出**：`nice` 调整优先级，`sched_stat` 导出 `CSTAT` 进程统计与 `QUEUE,Q0..Q3` 队列快照，支撑实验分析与自动化校验。
- **测试与压测程序**：`mfqtest`（基础并发 / `nice` / `wake` / `aging` / `mixed` / `share`）、`schedbench`（`cpu/io/mixed/fair/weight/stat` 统一基准入口）、`schedtest`、`statcollect`、`loadtest` 等。

程序设计细节与接口约定见 `docs/design/`：

- `01-调度器抽象层设计说明.md`：抽象层结构与文件职责
- `02-调度抽象层接口对齐说明.md`：接口与双实现对齐状态
- `03-编译启动与模式切换说明.md`：模式切换与启动行为
- `04-MFQ 核心参数冻结说明.md`：队列、时间片、Aging、Nice 参数
- `05-权重Nice与vruntime设计草案.md`：权重 Nice 设计
- `06-调度接口冻结说明.md`：`sched_ops` 冻结契约、调用上下文与锁规则
- `07-PCB字段与锁顺序复核.md`：PCB 字段、锁顺序与权重 Nice 复核

## 系统逻辑图

```mermaid
flowchart TD
    subgraph USER["用户态程序 (xv6-user)"]
        T1["mfqtest / schedtest / statcollect / loadtest"]
        T2["系统调用: nice / sched_stat / set_timeslice / set_priority"]
    end

    subgraph MECH["内核机制层 (kernel/proc.c, kernel/trap.c, kernel/sched.c)"]
        TRAP["trap.c: 时钟中断 -> sched_tick()"]
        RUN["proc.c: scheduler() 派发 / swtch 切换 / 统计与 account 结算"]
        YIELD["proc.c: yield_current() -> tick() -> 重新入队"]
        MAKE["proc.c: make_runnable() -> enqueue()"]
        SLEEP["proc.c: sleep()/wakeup()/wakeup_io()"]
        INIT["sched.c: scheduler_init() 编译期选择 current_scheduler"]
        OPS["sched_ops 统一接口: init / pick_next / enqueue / tick / set_nice / wake_io / queue_stat / account"]
    end

    subgraph POLICY["调度策略层"]
        RR["sched_rr.c: 轮转基线"]
        MFQ["sched_mfq.c: Q0~Q3 队列 + 时间片 + Aging + 唤醒晋升 + 权重 vruntime"]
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
2. **时钟路径**：定时器中断进入 `trap.c` 调用 `sched_tick()` → `yield_current(1)` → 策略 `tick(p)` 记账时间片并决定是否重新入队；`yield()` 主动让出不触发 `tick`。
3. **入队与选择**：进程进入 RUNNABLE 时统一走 `make_runnable()` → `enqueue()`；`scheduler()` 通过 `pick_next()` 取得下一个进程。MFQ 在 `mfq_lock` 内完成 Aging、同优先级最小 `vruntime` 选择与保序出队。
4. **运行时间结算**：派发时记录 `run_start_time`；时钟滴答与进程离开 CPU 时通过 `account()` 将实际运行周期按 nice 权重折算进 `vruntime`；`nice()` 变更前先按旧权重结算。
5. **统计导出**：`sched_stat` 从 `queue_stat()` 获取四级队列长度，并在进程退出时输出 `CSTAT` 与 CSV 快照。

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

# 开启 MFQ 跟踪日志
make build scheduler=mfq mfq_trace=1

# 编译 RR 基线
make build scheduler=rr

# 生成文件系统镜像（首次或更新用户程序后执行）
make fs

# 启动 QEMU（单核；与跟踪开关保持一致）
make run CPUS=1 scheduler=mfq mfq_trace=1
```

构建产物为 `target/kernel`，用户程序位于 `xv6-user/_*`。切换调度器前请执行 `make clean`，并在 `make run` 时同样传入 `scheduler` 与 `mfq_trace`，避免命令行变量不一致导致重新编译出不同配置。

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
| `schedbench weight <nice_lo> <nice_hi> <ticks>` | 统一基准的权重份额场景，例如 `schedbench weight 0 10 300` |
| `schedbench fair <workers> <ticks> [nice]` | 同 nice 多进程的 CPU 份额公平性 |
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
-> / $ schedbench weight 0 10 300
-> / $ statcollect
```

`schedbench` 串口日志可交给 `docs/experiment/scripts/analyze_schedbench_logs.py` 解析出每个 worker 的 `cpu_share`；批量运行时也可使用 `docs/experiment/scripts/run_qemu.sh` 配合完成标记自动退出 QEMU。

RR 基线：

```text
make run CPUS=1 scheduler=rr
-> / $ ls
-> / $ schedtest
```

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `kernel/include/sched.h` | 调度器统一接口 `struct sched_ops`、`sched_tick()` 声明 |
| `kernel/sched.c` | `current_scheduler` 定义、编译期模式选择与启动标识打印 |
| `kernel/sched_rr.c` | RR 轮转基线实现 |
| `kernel/sched_mfq.c` | MFQ 与权重 Nice（队列、时间片、Aging、唤醒晋升、`vruntime`、睡眠信用） |
| `kernel/proc.c` | 进程状态机、调度主循环、`yield_current/sched_tick/setnice`、统计与 `account` 结算 |
| `kernel/trap.c` | 时钟中断入口，接入 `sched_tick()` |
| `kernel/sysproc.c` | `nice`、`sched_stat` 等系统调用实现与参数校验 |
| `kernel/include/proc.h` | PCB 字段（统计、调度与 `vruntime` 相关字段） |
| `xv6-user/mfqtest.c` | MFQ 专项与权重份额测试 |
| `xv6-user/schedbench.c` | 统一调度基准入口（cpu/io/mixed/fair/weight/stat） |
| `xv6-user/statcollect.c` | 调度统计输出工具 |
| `docs/design/` | 调度器设计、接口冻结与 PCB / 锁顺序复核文档 |
| `docs/experiment/scripts/` | `schedbench` 日志解析脚本与 QEMU 运行助手 |
| `docs/test/` | 构建日志、双模式回归记录与完成检查 |
| `Makefile` | 构建、模式切换、文件系统镜像与 QEMU 启动入口 |

## 系统调用

| 调用 | 说明 |
| --- | --- |
| `nice(int value)` | 设置当前进程基础 nice 值，合法区间 `[-20, 19]`；MFQ 下映射到初始队列并参与权重计算；RR 下返回 -1 |
| `sched_stat(char *buf, int maxlen)` | 导出调度统计 CSV 文本，含四级队列长度、进程统计行与汇总行；RR 下返回 -1 |
| `set_timeslice` / `set_priority` | 原 Lab3 教学占位接口，不参与 MFQ 验收 |

## 验证文档

- 双模式编译与启动回归记录：`docs/test/A-双模式回归记录.md`
- 双模式编译日志：`docs/test/A-双模式编译-mfq.txt`、`docs/test/A-双模式编译-rr.txt`
- 双模式运行日志：`docs/test/A-运行-mfq.txt`、`docs/test/A-运行-rr.txt`
- 权重 Nice 编译日志：`docs/test/A-权重Nice-编译-mfq.txt`、`docs/test/A-权重Nice-编译-rr.txt`
- 历史正式实验数据与报告：`docs/experiment/`、`docs/release/`
