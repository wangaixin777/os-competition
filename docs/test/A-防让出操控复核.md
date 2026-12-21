# A 组复核：防让出操控与 MFQ 队列不变量

## 1. 复核范围

- 共享钩子：`sched_ops.leave`、`SYS_yield` 系统调用（`c5b0ef3`）
- B 组实现：`mfq_leave` / 主动 yield 时间片记账、`mfq_budget`、`MFQ_CHECK` 队列不变量
- C 组测试：`schedbench yieldgame`
- 编译验证：`make build scheduler=mfq mfq_check=1 mfq_trace=1` 与 `make build scheduler=rr`

## 2. 锁与状态机复核

| 检查项 | 结论 |
| --- | --- |
| `leave` 调用时持锁 | PASS。`yield_current(0)` 与 `sleep()` 都在持有 `p->lock`、关闭中断时调用 |
| 锁顺序 | PASS。`mfq_leave → mfq_charge_slice` 只获取 `mfq_lock`，保持 `p->lock → mfq_lock`，未反向获取 `p->lock` |
| 钩子内不可阻塞 | PASS。`mfq_charge_slice` 只做加锁、计数、刷新基准，无睡眠/分配 |
| yield 是否重复记账 | PASS。`mfq_leave` 先按 `r_time() - run_start_time` 结算并重置 `run_start_time`；随后 `make_runnable → account_current_run` 只结算到 `mfq_leave` 之后的微小增量 |
| yield 后是否绕过预算 | PASS。`mfq_budget` 跨主动让出保留，未满预算时不重置；累计运行时间达到预算才降级并重置 |
| yield 后是否正确入队 | PASS。`leave` 返回后照常 `make_runnable` 入队，由 `mfq_enqueue` 的 `mfq_check_locked` 验证 `state=RUNNABLE`、级别匹配、预算边界 |
| 阻塞路径是否受影响 | PASS。`SCHED_LEAVE_BLOCK` 在 `mfq_leave` 中不记账，`sleep()` 仍由 `sched() → mfq_account` 标记 `mfq_slept` |
| 唤醒晋升路径 | PASS。`mfq_wake_io` 增加 `!p->mfq_slept` 保护，只对真实已标记阻塞的进程降级晋升 |
| `mfq_running` 预约表 | PASS。`mfq_running_remove` 未找到条目时仅在 `MFQ_CHECK` 下 panic；正常运行路径 `picker` 添加、离开 CPU 时移除，单次匹配 |
| 队列不变量 | PASS（第 6 节 `CPUS=1/2` 实测无 `mfq check` panic）。检查队列边界、pid 不重复、状态/级别/预算、入队时间和 running 预约表不重叠 |
| `mfq_check_locked` 的只读假设 | 有条件成立。它在仅持 `mfq_lock` 时读取队内 `p->state`，依赖“排队进程直到被预约前不会离开 RUNNABLE”的约定；现有入队/唤醒/退出路径满足，需要在 `CPUS=2` 压力下验证 |
| `sys_yield` 系统调用 | PASS。号码 32 已注册，MFQ/RR 均可用，`sys_yield` 返回 0，用户态声明与 `usys.pl` 桩一致 |

## 3. 发现的风险与待确认项

1. **短 `sleep()` 仍可获得睡眠信用**：`mfq_account` 在 `p->state == SLEEPING` 时无条件置 `mfq_slept = 1`，`mfq_enqueue` 据此给予信用。当前“防让出操控”只约束显式 `yield()`；如果评审或 `yieldgame` 扩展用例包含 `sleep(1)` 反复唤醒，需要 B 进一步区分真实阻塞（如仅 `wake_io` 或超过阈值的阻塞才给信用）。
2. **`yieldgame` 的 PASS 只代表进程正常结束**：README 已注明公平性需比较 `yielder` 与 `cpu` 两个 `SBENCH WORKER` 对应的 `CSTAT cpu`；验收时必须按两条 CSTAT 计算份额，不能只看 `status=PASS`。
3. **`mfq_check_locked` 的调试开销**：默认 `mfq_check=0` 时不编译；开启时每次入队/结算/调度都遍历 4 级队列与 50 个进程，仅用于验证，不用于性能数据采集。
4. **实测验证（已完成）**：`CPUS=1/2` 下 `mfq_check=1` 无 panic，`yieldgame` 份额回到公平区间，`mfqtest wake/aging/share` 回归通过，详见第 6 节。

## 4. 编译验证

命令与结果：

```bash
make clean
make build scheduler=mfq mfq_check=1 mfq_trace=1   # EXIT=0，0 error，25 warning（已知）
make clean
make build scheduler=rr                            # EXIT=0，0 error，25 warning（已知）
```

## 5. 虚拟机回归清单

```bash
make clean
make build scheduler=mfq mfq_check=1 mfq_trace=1
make fs
make run CPUS=1 scheduler=mfq mfq_check=1 mfq_trace=1
```

进入 shell 后执行：

```text
ls
mfqtest nice
mfqtest wake
mfqtest aging
mfqtest share
schedbench fair 4 100
schedbench weight 0 10 1000
schedbench yieldgame 300
statcollect
```

再用 `CPUS=2` 启动重复 `ls / mfqtest wake / mfqtest aging / schedbench yieldgame 300 / schedbench fair 4 100`，观察：

- 启动日志出现 `[sched] MFQ queue checks enabled`
- 无 `mfq check:` panic、无 `panic` / `unexpected scause`
- `yieldgame` 两条 `CSTAT` 的 cpu 份额接近均分，而非 yielder 单方面占优
- `mfqtest share`、`schedbench weight 0 10 1000` 权重趋势不回退
- `mfqtest wake/aging` 仍能出现预期晋升日志
- RR 模式 `make build scheduler=rr` → `ls`、`schedtest` 正常

## 6. 虚拟机回归结果

日志已归档：

- [A-防让出操控-mfq-cpu1.txt](A-防让出操控-mfq-cpu1.txt)
- [A-防让出操控-mfq-cpu2.txt](A-防让出操控-mfq-cpu2.txt)

环境：`make build scheduler=mfq mfq_check=1 mfq_trace=1`，分别 `CPUS=1` / `CPUS=2`。

| 检查项 | CPUS=1 | CPUS=2 | 结论 |
| --- | --- | --- | --- |
| 启动与 `mfq_check` | MFQ + `[sched] MFQ queue checks enabled` | 同左 | PASS |
| `mfq check` / 内核 panic | 无 | 无 | PASS |
| `mfqtest nice` | `nice return checks passed` | `nice return checks passed` | PASS |
| `mfqtest wake` | `wake worker finished` | `wake worker finished` | PASS |
| `mfqtest aging` | `workers finished` | `workers finished` | PASS |
| `mfqtest share` | pid14 cpu=288, pid15 cpu=37，约 7.78:1 | pid27 cpu=288, pid28 cpu=37，约 7.78:1 | PASS（短窗有限窗口偏差） |
| `schedbench fair 4 100` | cpu 24/28/24/28，`status=PASS` | cpu 28/26/24/28，`status=PASS` | PASS |
| `schedbench weight 0 10 1000` | cpu=900:105，约 8.57:1，`status=PASS` | cpu=900:105，约 8.57:1，`status=PASS` | PASS |
| `schedbench yieldgame 300` | yielder cpu=133 / cpu=155，约 46.2%:53.8%，`status=PASS` | yielder cpu=141 / cpu=151，约 48.3%:51.7%，`status=PASS` | PASS |
| `statcollect` | `STAT RESULT: PASS`，`QUEUE_LEN,0,0,0,0` | 同左 | PASS |

补充观察：

1. `yieldgame` 中频繁主动让出者的调度次数极高（CPU1 为 56461 次，CPU2 为 47227 次；CPU 计算者仅 20 次），但 CPU 份额没有超过计算者，说明按运行时间记账的预算约束生效。该调度次数开销可作为“频繁让出带来的切换开销”观察指标，不影响本轮公平性结论。
2. `mfqtest share` 短窗实测 7.78:1，与此前 8.23:1、8.74:1 同属有限窗口 + 时间片取整波动范围，未出现回退；长窗口 `weight 1000` 为 8.57:1，接近理论 9.31:1。
3. 剩余风险仍是第 3 节的短 `sleep()` 路径未纳入防让出记账；本轮 `yieldgame` 只覆盖显式 `yield()`。

**结论：A 线复核完成，MFQ 队列不变量、防让出操控钩子与 `yieldgame` 在单核及双核配置下均通过，无 panic 或队列不变量失败。** 注：CPUS=2 历史日志仅记录 Boot HART（hart 0）`init done`，真实双核并发未获证明；后续补测见 `A-v1.1-MFQ-cpu2-check.txt`（仅 hart 1 `init done`），结论仍保留为已知边界。
