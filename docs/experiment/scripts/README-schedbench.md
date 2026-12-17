# schedbench 测试框架与创新实验解析

> C 组 · 2026-12-17 · 面向 schedbench 创新实验（同权公平 / 权重份额等），
> 独立于既有 18 项正式实验（`analyze_scheduler_logs.py` 锁定），不改动历史数据。

## 1. 测试程序 `xv6-user/schedbench.c`

一个统一入口覆盖五类场景，复用 loadtest/mfqtest 的 fork+pipe 同步模式与内核 CSTAT 统计接口。

| 场景 | 命令 | 说明 |
| --- | --- | --- |
| CPU 密集 | `schedbench cpu <workers> <ticks>` | 与 `loadtest cpu` 等价 |
| IO 阻塞 | `schedbench io <workers> <rounds>` | 与 `loadtest io` 等价 |
| 混合 | `schedbench mixed [long] [short]` | 与 `mfqtest mixed` 等价（默认 160/24） |
| 同权公平 | `schedbench fair <workers> <ticks> [nice]` | 相同 nice 的进程同时开跑，测 CPU 份额是否均匀 |
| 权重份额 | `schedbench weight <nice_lo> <nice_hi> <ticks>` | 2 进程不同 nice，测份额比 |
| 统计导出 | `schedbench stat` | 复用 `sched_stat`，等价 statcollect 核心 |
| 压力（预留） | `schedbench stress <workers> <ticks>` | 等价 CPU 密集大批量 |
| 主动让出（预留） | `schedbench yieldgame` | 返回 BLOCKED，待内核暴露 yield 接口 |

输出格式（自描述，供解析）：

```
SBENCH START scenario=cpu workers=4 ticks=500 window=61
SBENCH WORKER pid=4 role=worker nice=0
...
CSTAT pid=4 name=schedbench wait=... response=... turnaround=... cpu=... dispatches=...
...
SBENCH RESULT scenario=cpu workers=4 status=PASS elapsed_ticks=503
```

统计口径：本程序不自行计算调度指标，全部依赖内核 CSTAT（与既有实验同源），
工作进程 PID 由 `SBENCH WORKER` 显式声明，无需再猜父进程 PID。

## 2. 解析脚本 `analyze_schedbench_logs.py`

```bash
python3 docs/experiment/scripts/analyze_schedbench_logs.py \
  --logs docs/experiment/raw_data/baseline_v1.0-stable/*.txt \
  --out-dir docs/experiment/baseline_v1.0-stable \
  --cpus 1
```

输出：

- `schedbench_worker_metrics.csv`：逐进程数据（含 `cpu_share` 份额列）
- `schedbench_run_summary.csv`：每轮汇总
- `schedbench_validation_report.txt`：完整性校验

校验项：调度模式 / HART 数量、START 是否配对 RESULT（测试未完成）、
RESULT 状态（FAIL 异常）、worker 是否缺 CSTAT（漏统计）、PID 是否重复、CSTAT 字段完整性。

## 3. QEMU 运行助手 `run_qemu.sh`

非交互启动 xv6，每次执行一个测试命令并抓取串口日志（含 NUL 字节），通过轮询完成标记受控退出：

```bash
run_qemu.sh <logfile> <cpus> <boot_delay> <max_cmd_wait> <marker> <cmd>
```

示例：

```bash
run_qemu.sh /tmp/rr_cpu.txt 1 12 900 "SBENCH RESULT" "schedbench cpu 4 500"
```

## 4. 扩展预留（待 A/B 接口支持）

- `yieldgame`：主动让出场景，需要内核侧暴露 `yield` 系统调用（或时钟让出接口）。
- 权重份额的 vruntime 语义：当前内核 `nice` 只映射到 MFQ 队列层级（Q0~Q3），
  真正的按权重（`1024×1.25^-nice`）CPU 份额待 B 组 vruntime 实现；`weight` 场景现记录「优先级份额」。

## 5. 对 A/B 的接口需求（不擅自修改 A/B 代码）

1. `Makefile` 的 `UPROGS` 需注册 `$U/_schedbench`（当前用 `make xv6-user/_schedbench` 模式规则 +
   `mcopy` 注入 `fs.img` 绕过，未改 Makefile）。
2. `yieldgame` 需要内核暴露 yield 系统调用。
3. 权重份额实验依赖 B 组 vruntime / 权重 Nice 实现。


## 6. 基线采集结果

基于 v1.0-stable 冻结版本，在独立副本中完成 RR/MFQ
两种调度模式、三类负载的单轮基线采集。

- 有效实验：6/6。
- 工作进程数据：24条。
- 数据结构校验问题数：0。
- MFQ CPU 自动测试出现超时后，手动复测成功。
- 诊断日志独立保存，不参与有效数据统计。

原始日志：`../raw_data/baseline_v1.0-stable/`

统计结果：`../baseline_v1.0-stable/`

运行助手每次只执行一个测试命令，不覆盖已有非空日志。
未检测到完成标记时返回非零状态。
完成标记不等同于 PASS，仍需解析实际实验结果。

fair、weight 当前记录为创新功能实现前的预实验结果，
正式权重验证须在 B 组功能落地后采用同级队列及共同采样窗口。
