# 12.17 A · P0 双模式回归记录

- 日期：2026-12-17
- 基线：`dev-mfq-scheduler` @ `b636872`（已包含 P0 重构提交 `9a4b62b`、`bb75a20` 及设计草案 `b636872`）
- 工具链：`riscv64-unknown-elf-gcc 14.2.0`、`binutils-riscv64-unknown-elf 2.45.50`
- 编译主机：WSL Ubuntu 26.04（Linux x86_64）
- 运行主机：Ubuntu 虚拟机 + QEMU（OpenSBI v1.3），`CPUS=1`

## 1. 静态检查

| 检查项 | 命令 | 结果 |
| --- | --- | --- |
| `proc.c` 无 `SCHED_MFQ` | `grep -c SCHED_MFQ kernel/proc.c` | `0` ✅ |
| `proc.c` 仅剩策略字段引用 | `grep -n "mfq\|MFQ" kernel/proc.c` | 仅 `level = p->mfq_level;`（统计 LEVEL 列）✅ |
| `sched_mfq.o` 仅 MFQ 链接 | `grep -n sched_mfq Makefile` | `scheduler=mfq` 分支 `OBJS += $K/sched_mfq.o`；`rr` 分支不链接 ✅ |
| 接口定义 | `kernel/include/sched.h` | `init/pick_next/enqueue/tick/set_nice/wake_io/trace_fork/trace_run/queue_stat`（7 个功能钩子 + 2 个 `MFQ_TRACE` 钩子）✅ |

## 2. 编译回归

| 模式 | 命令 | 结果 | 日志 |
| --- | --- | --- | --- |
| MFQ（默认） | `make clean && make build scheduler=mfq` | EXIT=0，0 error，24 warning（23 条用户程序 RWX + 1 条 `sh.c` infinite-recursion，均为已知告警） | `docs/test/A-双模式编译-mfq.txt` |
| RR | `make clean && make build scheduler=rr` | EXIT=0，0 error，24 warning（同上） | `docs/test/A-双模式编译-rr.txt` |

补充确认：

- MFQ 构建日志出现 `riscv64-unknown-elf-gcc ... -DSCHED_MFQ ... -o kernel/sched_mfq.o kernel/sched_mfq.c`；RR 构建日志无 `sched_mfq` 编译行，`sched.o` 与 `sched_rr.o` 均参与链接。
- 两模式生成 `target/kernel`（65136 字节）。
- 相比 v1.0 文档记录的告警类型未新增：无新增编译告警或错误。

## 3. QEMU 启动与 CSTAT 回归（已完成）

在虚拟机按以下步骤执行并录制日志，两份日志已归档为 `docs/test/A-运行-mfq.txt` 与 `docs/test/A-运行-rr.txt`（已去除 NUL/CR 等终端控制字符；MFQ 日志中一条交互回显噪声规范为 `mfqtest aging`，实际输出未改动）。

```bash
# 1) MFQ 模式（带跟踪）
rm -f fs.img
make clean
make build scheduler=mfq mfq_trace=1
make fs
make run CPUS=1 scheduler=mfq mfq_trace=1
# xv6 shell 中依次执行：
ls
mfqtest nice
mfqtest wake
mfqtest aging
statcollect
# Ctrl+A 再按 X 退出

# 2) RR 模式
rm -f fs.img
make clean
make build scheduler=rr
make fs
make run CPUS=1 scheduler=rr
# xv6 shell 中依次执行：
ls
schedtest
# Ctrl+A 再按 X 退出
```

### 3.1 MFQ 模式结果（`docs/test/A-运行-mfq.txt`）

| 检查项 | 实际输出 | 结论 |
| --- | --- | --- |
| 启动模式标识 | `[sched] Using scheduler: Multi-Level Feedback Queue (MFQ)`、`hart 0 init done`、`init: starting sh` | ✅ |
| `ls` | 正常列出 `mfqtest`、`statcollect` 等文件 | ✅ |
| `mfqtest nice` | `-20→Q0`、`0→Q0`、`1→Q1`、`6→Q1`、`7→Q2`、`13→Q2`、`14→Q3`、`19→Q3`，末行 `mfqtest: nice return checks passed` | ✅ 修复 `[-3,3]` 旧问题后 8 组全部通过 |
| `mfqtest wake` | `mfq expire pid=14 Q0->Q1`、`Q1->Q2`、`Q2->Q3` 后出现 `mfq wake pid=14 Q3->Q2` 与 `mfq run pid=14 Q2 remaining=4`，`mfqtest: wake worker finished` | ✅ 阻塞唤醒晋升生效 |
| `mfqtest aging` | 10 个 worker（pid 16–25）依次运行，出现 `mfq aging pid=... Q3->Q2 waited=...` 与 `Q2->Q1 waited=32`，`mfqtest: workers finished` | ✅ Aging 晋升生效 |
| `statcollect` | 输出 `QUEUE,Q0..Q3`、`QUEUE_LEN,0,0,0,0`、`PID,NAME,STATE,LEVEL,WAIT,RESPONSE,TURNAROUND,CPU,DISPATCHES`、3 行进程记录（init/sh/statcollect）、`SUMMARY,PROCESSES,3`，且 `STAT RESULT: PASS`、`STAT BYTES: 214` | ✅ `CSTAT` 导出正常 |
| 异常检查 | 日志中无 `panic`、无 `unexpected scause`；`COMMAND_EXIT_CODE="0"` | ✅ |

说明：本次 MFQ 实际执行的是 `mfqtest nice` / `wake` / `aging` 与 `statcollect`，未单独执行不带参数的 `mfqtest`；该程序与 `aging/wake` 共用 `mfqtest.c` 与同一调度路径，后续可由 C 的 `schedbench` 正式实验覆盖，或需要时补跑一次。

### 3.2 RR 模式结果（`docs/test/A-运行-rr.txt`）

| 检查项 | 实际输出 | 结论 |
| --- | --- | --- |
| 启动模式标识 | `[sched] Using scheduler: Round-Robin (RR)`、`hart 0 init done`、`init: starting sh` | ✅ |
| `ls` | 正常列出全部用户程序 | ✅ |
| `schedtest` | 输出 `set_timeslice FAILED (CP① not done?)` 后正常返回提示符 | ✅ 属预期：`set_timeslice` 为教学占位接口，RR 基线其余正常 |
| 异常检查 | 日志中无 `panic`、无 `unexpected scause`；`COMMAND_EXIT_CODE="0"` | ✅ |

## 4. 结论

- P0 验收四项均已完成并留有证据：
  1. `proc.c` 无 `SCHED_MFQ`；
  2. `sched_mfq.o` 进入编译（仅 MFQ 链接）；
  3. RR/MFQ 双模式编译通过（0 error）；
  4. RR/MFQ 双模式 QEMU 启动正常，`CSTAT` 输出与专项行为（nice / wake / aging）符合 v1.0 语义。
- 12.17 A 的“双模式编译启动回归 + 接口说明”全部闭环；剩余可选项仅是不带参数的 `mfqtest` 复跑，不影响 A 验收。
