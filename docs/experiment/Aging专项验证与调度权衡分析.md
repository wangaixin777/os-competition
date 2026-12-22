# 算法实验组 Aging 专项验证与调度权衡分析

## Aging 专项验证

数据来自仓库快照 `1600a05` 中的 `docs/experiment/logs/mfq_aging.log`。日志记录为单核 QEMU、MFQ 模式，执行 `mfqtest aging`，工作进程为 PID 4–13。10 个工作进程均正常结束。54 次 Aging 晋升均能与同一 PID 在目标队列中的后续运行记录配对，且该运行发生在该 PID 下一次晋升之前。

| 原始日志行号 | 记录 | 结论 |
| --- | --- | --- |
| 306 | `mfq aging pid=4 Q3->Q2 waited=37` | PID 4 从 Q3 升至 Q2，本轮最大晋升触发等待为 37 个定时器间隔 |
| 314 | `mfq run pid=4 Q2 remaining=4` | 同一进程随后在 Q2 获得 CPU，剩余时间片为 4 ticks |
| 346 | `CSTAT pid=13 name=mfqtest wait=239 response=9 turnaround=265 cpu=26 dispatches=9` | 工作进程的最大累计就绪等待为 239 ticks |
| 369 | `mfqtest: workers finished` | 所有工作进程结束并被回收 |

`CSTAT wait` 是进程在各个就绪区间等待 CPU 的总和。Aging 的 `waited` 从进入当前级队列起算，达到 32 个定时器间隔时，在调度选取前晋升一级并重置该级计时。37 是日志中最大的晋升触发等待。现有日志无法求出所有进程从入队到实际运行的最大单次等待时间，也无法据此推导等待上界。

## 三类负载的单轮对比

每行统计 4 个工作进程，排除负责创建和回收它们的父进程。响应、周转取算术平均，就绪等待取进程累计等待的最大值。调度次数是工作进程实际获得 CPU 的次数之和。

| 负载 | 模式 | 平均响应 / ticks | 平均周转 / ticks | 最大累计就绪等待 / ticks | 工作进程调度次数 | 原始日志 |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| CPU 密集 | RR | 1.50 | 502.25 | 377 | 507 | `rr_cpu_500.log` |
| CPU 密集 | MFQ | 1.50 | 502.25 | 386 | 81 | `mfq_cpu.log` |
| I/O 阻塞 | RR | 0.00 | 30.50 | 0 | 36 | `rr_io_retry.log` |
| I/O 阻塞 | MFQ | 0.00 | 30.50 | 0 | 36 | `mfq_io.log` |
| 长短混合 | RR | 1.50 | 60.25 | 21 | 164 | `rr_mixed.log` |
| 长短混合 | MFQ | 1.50 | 64.25 | 28 | 31 | `mfq_mixed.log` |

- **CPU 密集。** MFQ 调度次数约减少 84.0%，两组均在 503 ticks 内完成，平均响应和周转持平。MFQ 最大累计就绪等待多 9 ticks。负载按经过的 tick 控制时长，因此本轮数据无法推断固定计算量下的吞吐增益。
- **I/O 阻塞。** 两组均在 32 ticks 内完成 4 个工作进程各 8 轮交互。零响应和零等待表示未测到整 tick 的差异。I/O 唤醒晋升的功能证据见 `mfq_wake.log`。
- **长短混合。** MFQ 调度次数约减少 81.1%。长任务周转在两组均为 160 ticks，三个短任务的平均周转从 27.00 增至 32.33 ticks，整体平均周转增加 4 ticks。

## 复现与正式数据

对应原始日志位于仓库 `docs/experiment/logs/`。现有日志早于版本标签，且未逐份标注源码提交号。上述数据为每种负载、每种模式各一轮的试跑结果。正式结论需用冻结提交 `eb733613cbd391b13e167616954cab18280df8f6` 上的 18 次实验记录更新。

在独立 Ubuntu 测试副本内执行：

```bash
git switch --detach v1.0-stable
git rev-parse HEAD
make clean && make build scheduler=mfq mfq_trace=1 && make fs && make run scheduler=mfq mfq_trace=1 CPUS=1
```

在 xv6 中运行 `mfqtest aging`，保存串口日志，按 PID 核对晋升目标与随后实际运行的队列。三类负载分别运行 `loadtest cpu`、`loadtest io` 和 `mfqtest mixed`。正式对照实验使用同一冻结提交、CPU 数和负载参数，两种模式均关闭逐次调度跟踪，Aging 专项单独开启跟踪。
