# 12.17 A · 完成检查清单

> 角色 A（基线、工程与集成） · 日期 2026-12-17

## 1. 本地仓库状态说明

- 开始时本地 `dev-mfq-scheduler` 停在 `fb072d2`，落后 `origin/dev-mfq-scheduler` 6 个提交。
- 已快进到 `b636872`，纳入今天 10:22–10:33 已推送到远端的上游提交：
  - `9a4b62b refactor: 迁移 MFQ 就绪队列和 Aging 到独立模块`
  - `bb75a20 refactor: 通过调度接口接入时钟、Nice 和 I/O 唤醒`
  - `b636872 docs: 设计权重 Nice、vruntime 与睡眠信用`
- 本地提交 `d3239dd`（接口冻结文档 + 双模式编译日志）与 `ae50d3d`（实验归档）已随分支推送；本次补充运行日志与状态更新后按仓库流程提交。
- 未跟踪的 `docs/design/优化实施分工表.docx` 未纳入提交。

## 2. 12.17 A 计划项逐条核对

| 计划项 | 状态 | 做了什么 / 证据 |
| --- | --- | --- |
| 冻结 `sched_ops` 新接口（`tick` / `set_nice` / `queue_stat`） | ✅ 完成 | 核对 `kernel/include/sched.h` 冻结接口；新增 `docs/design/06-调度接口冻结说明.md`，逐钩子列出调用点、锁前提、返回值语义、RR/MFQ 对齐状态与对 B/C 的约定；同步重写 `docs/design/02-调度抽象层接口对齐说明.md`（旧版仍写已不存在的 `dequeue`/`time_tick`），并修正 `01-调度器抽象层设计说明.md`、`03-编译启动与模式切换说明.md`、`04-MFQ 核心参数冻结说明.md` 的过时描述 |
| MFQ 迁出 `proc.c`（P0 验收：`proc.c` 无 `SCHED_MFQ`） | ✅ 完成并复核 | 复核当前代码：`grep -c SCHED_MFQ kernel/proc.c` = **0**；MFQ 队列、`mfq_lock`、Aging、时间片、Nice 映射、I/O 唤醒晋升均在 `kernel/sched_mfq.c`；模式选择/`current_scheduler` 在 `kernel/sched.c` |
| `Makefile` 加入 `sched_mfq.o` | ✅ 完成并复核 | `scheduler=mfq` 分支 `OBJS += $K/sched_mfq.o`；`scheduler=rr` 不链接；`sched.o` 常驻；`force-scheduler` 已覆盖 `sched.o / sched_mfq.o / sysproc.o` |
| RR/MFQ 双模式编译回归 | ✅ 完成 | 在 WSL Ubuntu 26.04 临时搭建 `riscv64-unknown-elf-gcc 14.2.0` 工具链执行两轮 `make clean && make build`：两模式均 **EXIT=0 / 0 error / 24 warning**（23 条用户程序 RWX + 1 条 `sh.c` infinite-recursion，均为已知告警，无新增）。日志：`docs/test/A-双模式编译-mfq.txt`、`docs/test/A-双模式编译-rr.txt` |
| RR/MFQ 双模式 QEMU 启动 + `CSTAT` 回归 | ✅ 完成 | 在 Ubuntu 虚拟机 + QEMU（OpenSBI v1.3、`CPUS=1`）按 [A-双模式回归记录.md](A-双模式回归记录.md) 第 3 节执行并录制：<br>• MFQ（`A-运行-mfq.txt`）：启动标识正确；`mfqtest nice` 8 组映射 + `nice return checks passed`；`mfqtest wake` 出现 `Q3->Q2` 晋升与 `wake worker finished`；`mfqtest aging` 10 worker 出现 `Q3->Q2`/`Q2->Q1` 晋升与 `workers finished`；`statcollect` 输出 `QUEUE_LEN,0,0,0,0`、`SUMMARY,PROCESSES,3`、`STAT RESULT: PASS`；无 panic。<br>• RR（`A-运行-rr.txt`）：启动标识正确；`ls` 正常；`schedtest` 返回 `set_timeslice FAILED (CP① not done?)`（教学占位，预期）并正常回提示符；无 panic。<br>• 两日志 `COMMAND_EXIT_CODE="0"` |
| 输出接口说明给 B/C | ✅ 完成 | `docs/design/06-调度接口冻结说明.md` 第 5 节写明 B 只改 `sched_mfq.c` + `proc.h`、策略字段锁归属、最小 `vruntime` 约束；第 6 节写明 C 的 `CSTAT`/CSV 字段不变、`nice` 范围、RR 返回值、回归清单 |

## 3. 复核中确认的要点与发现

1. **旧 bug 已被上游修复并复核确认**：v1.0 `kernel/sysproc.c` 的 `sys_nice` 曾硬编码 `[-3, 3]` 校验，会与 `mfqtest nice`（`-20..19`）冲突；`bb75a20` 已移除该错误校验，现在由 `setnice()` 统一校验 `[-20, 19]`，与 v1.0 历史测试日志和用户程序预期一致。QEMU 运行 `mfqtest nice` 8 组映射全部通过，已实测确认。
2. **行为等价性核对**：
   - `yield_current(1)` 调用 `tick(p)`：MFQ `mfq_remaining == 0` 才重入队并降级，否则继续运行；RR `rr_tick` 恒返回 1，等价原 `yield()`。
   - `yield()` 走 `yield_current(0)`，不调用 `tick`，保留剩余时间片，与 v1.0 一致。
   - `allocproc/fork/setnice` 的 Nice 处理经 `set_nice` 钩子；`wakeup_io` 经 `wake_io` 钩子；`queue_stat` 仅拷贝四级长度，`CSTAT` 字段未变。
   - `MFQ_TRACE` 跟踪行（`mfq fork/run/expire/wake/aging`）格式与语义保持；运行日志中 `Q3->Q2` 唤醒晋升与 `aging` 晋升均可观察到。
3. **遗留小项（不阻塞 A，已按分工留给 B）**：
   - `kernel/sched_mfq.c` 中 `mfq_age` 上方注释“Visit high levels first”与实际循环（从 Q1 到 Q3 低到高）不一致，按分工在 B 12.19 的任务中修正。
   - `proc.c` 仍引用 `p->mfq_level` 用于 `CSTAT` 的 `LEVEL` 字段（RR 下该字段恒为 0；RR 模式 `sys_sched_stat` 本身返回 -1，不影响输出），属于既定统计接口字段，未改动。
4. **可选补跑项**：MFQ 日志中实际执行的是 `mfqtest nice` / `wake` / `aging` 与 `statcollect`，未单独执行不带参数的 `mfqtest`；与 `aging/wake` 共用同一调度路径，如需可补跑一次。

## 4. 本次产生的文件变更

| 文件 | 类型 | 说明 |
| --- | --- | --- |
| `docs/design/06-调度接口冻结说明.md` | 新增 | 给 B/C 的冻结接口与锁/行为契约说明 |
| `docs/design/02-调度抽象层接口对齐说明.md` | 更新 | 对齐冻结后的 9 个钩子与当前调用路径 |
| `docs/design/01-调度器抽象层设计说明.md` | 更新 | 修正接口图、文件清单、编译切换说明 |
| `docs/design/03-编译启动与模式切换说明.md` | 更新 | 修正 `force-scheduler` 与链接说明 |
| `docs/design/04-MFQ 核心参数冻结说明.md` | 更新 | 2.5 接口规范对齐冻结后的 MFQ 钩子列表 |
| `docs/test/A-双模式编译-mfq.txt` | 新增 | MFQ 模式完整编译日志 |
| `docs/test/A-双模式编译-rr.txt` | 新增 | RR 模式完整编译日志 |
| `docs/test/A-运行-mfq.txt` | 新增 | MFQ 模式 QEMU 启动与专项/CSTAT 运行日志 |
| `docs/test/A-运行-rr.txt` | 新增 | RR 模式 QEMU 启动与 `schedtest` 运行日志 |
| `docs/test/A-双模式回归记录.md` | 新增 | 静态检查 + 编译结果 + 双模式运行结果 |
| `docs/test/A-完成检查.md` | 新增 | 本文件 |

## 5. 后续

1. 12.17 A 各项已闭环，无需再补运行（可选补跑不带参数的 `mfqtest`）。
2. B 可从 `sched_mfq.c` 的干净实现开始 12.17 权重 Nice 工作；C 可按 `docs/design/06-调度接口冻结说明.md` 第 6 节继续 `schedbench.c` 与解析脚本。
