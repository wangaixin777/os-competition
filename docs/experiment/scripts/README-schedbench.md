# schedbench 测试框架与创新实验解析

> 测试验收组 · 2026-12-17 · 面向 schedbench 创新实验（同权公平 / 权重份额等），
> 独立于既有 18 项正式实验（`analyze_scheduler_logs.py` 锁定），不改动历史数据。

## 1. 测试程序 `xv6-user/schedbench.c`

一个统一入口覆盖多类场景，复用 loadtest/mfqtest 的 fork+pipe 同步模式与内核 CSTAT 统计接口。

| 场景 | 命令 | 说明 |
| --- | --- | --- |
| CPU 密集 | `schedbench cpu <workers> <ticks>` | 与 `loadtest cpu` 等价 |
| IO 阻塞 | `schedbench io <workers> <rounds>` | 与 `loadtest io` 等价 |
| 混合 | `schedbench mixed [long] [short]` | 与 `mfqtest mixed` 等价（默认 160/24） |
| 同权公平 | `schedbench fair <workers> <ticks> [nice]` | 相同 nice 的进程同时开跑，测 CPU 份额是否均匀 |
| 权重份额 | `schedbench weight <nice_lo> <nice_hi> <ticks>` | 2 进程不同 nice，测份额比 |
| 统计导出 | `schedbench stat` | 复用 `sched_stat`，等价 statcollect 核心 |
| 压力（预留） | `schedbench stress <workers> <ticks>` | 等价 CPU 密集大批量 |
| 主动让出 | `schedbench yieldgame [ticks]` | 两个同权进程竞争，一个频繁 `yield()`，另一个持续计算，默认 100 ticks |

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

## 4. 主动让出与权重份额验证

- 用 `make run scheduler=mfq mfq_check=1 CPUS=1` 启动已更新文件系统镜像的测试副本。启动日志应有 `[sched] MFQ queue checks enabled`。在 xv6 运行 `schedbench yieldgame 300`，按 `SBENCH WORKER` 的 `yielder` 和 `cpu` 角色匹配 `CSTAT cpu`，比较两者份额。`PASS` 表示工作进程正常结束，公平性需根据两条 `CSTAT` 单独判定。可再用 `CPUS=2` 和 `mfqtest wake`、`mfqtest aging` 覆盖并发及晋升路径。
- 权重份额的 vruntime 语义：A 已把按权重（`1024×1.25^-nice`）的 `vruntime` 结算集成到 `sched_mfq.c`；
  `weight` 场景现可直接用于验证权重份额（两个持续运行的进程进入同级队列后资源分配应接近权重比）。

## 5. 对工程集成组与算法实验组的接口需求（不擅自修改工程集成组与算法实验组代码）

1. `Makefile` 的 `UPROGS` 已注册 `$U/_schedbench`（A 集成），`make build` / `make fs` 会直接编入镜像。
2. 权重份额实验依赖算法实验组 vruntime / 权重 Nice 实现。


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
正式权重验证须在算法实验组功能落地后采用同级队列及共同采样窗口。


## 7. 扩展性能指标与统计口径

2026-12-18 新增 `schedbench_metrics.py`，
由 `analyze_schedbench_logs.py` 调用。

| 指标 | 计算口径 |
|---|---|
| P95响应时间 | 最近秩法，响应时间升序后取第ceil(0.95n)个值 |
| 吞吐量 | 完成的工作进程数量 / 实验elapsed_ticks |
| CPU份额 | 工作进程CPU时间 / 同次实验全部工作进程CPU时间 |
| Jain公平性 | (CPU时间总和)^2 / (进程数 × CPU时间平方和) |
| 加权Jain指数 | 对各进程CPU时间除以理论Nice权重后计算Jain指数 |
| 理论CPU份额 | 进程权重 / 同组进程权重总和 |
| CPU份额偏差 | 实测份额减理论份额，单位为百分点 |
| CPU时间比偏差 | (实测比例 / 理论比例 - 1) × 100% |

理论Nice权重采用 round(1024 × 1.25^(-nice))。

统计注意事项：

- 吞吐量单位为工作进程/tick，不是I/O操作次数或每秒吞吐量。
- CPU总时间为0时，Jain指数及CPU份额留空。
- 混合负载不直接使用原始CPU时间判定公平性。
- 不同权重进程的原始Jain指数不能作为加权公平性验收依据。
- 少量工作进程的P95通常等于最大响应时间。
- 全生命周期CPU份额不等于严格同级队列稳态份额。
- 校验发现工作进程缺失、统计缺失或实验FAIL时排除相关run。
- 数据结构校验通过不代表调度算法性能验收通过。

扩展指标归档见 `../metrics_extension/`。
原有基线和创新前预实验数据保持不变。
