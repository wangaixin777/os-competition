# B 组权重 Nice 份额复核

## 同级选择与睡眠信用

以开发分支 `231ab5b` 为复核基线。调度器优先选最高非空队列，在同级选择最小 `vruntime`，相同值按入队顺序选取。权重 1024 与 110 对应 Nice 0 和 Nice 10，理论 CPU 时间比为 9.3091:1，份额为 90.30% 和 9.70%。

真实阻塞后的首次入队将 `vruntime` 下限设置为目标级基准减去一个标准权重时间片，最低为零。唤醒入队时消耗阻塞标记，主动让出不触发这一信用。重新入队前先在进程锁内结算已消耗的 CPU 时间，再通过队列锁发布进程，避免其他核按结算前的值选取该进程。Nice 变化前先结算旧权重。

## 份额与证据

| 验证 | Nice 0 CPU | Nice 10 CPU | 比值 | 证据 |
| --- | ---: | ---: | ---: | --- |
| QEMU `mfqtest share`，320 ticks | 288 | 35 | 8.23:1 | [串口日志](A-权重Nice-运行-mfq.txt#L460)，工作进程 PID 16、17 |
| QEMU `schedbench weight 0 10 300` | 268 | 35 | 7.66:1 | [串口日志](A-权重Nice-运行-mfq.txt#L684)，工作进程 PID 25、26 |
| QEMU `schedbench weight 0 10 1000` | 900 | 103 | 8.74:1 | [终端截图](A-权重Nice-schedbench-weight1000.png)，工作进程 PID 14、15 |
| 宿主机模型，两个工作进程始终有任务，20,000 个模拟 tick | 18,060 | 1,940 | 9.3093:1 | 从当前 `sched_mfq.c` 编译策略，替换锁、PCB 和时钟进行确定性验证 |

宿主机用例还检查了同级最小值选择、相同值的 FIFO 次序，以及真实阻塞进程的信用上限。此处 QEMU 数据复算自队友已归档的运行记录。300 tick 的 7.66:1 低于原记录所列的 8:1 短窗下限。1000 tick 的 8.74:1 比理论比低约 6.1%，对应两个工作进程合计 CPU 时间中的 89.73% 和 10.27%。现有 QEMU 数据覆盖进程全程，包括初始分级、暖机和结束阶段。样本不足以确认严格同级稳态比或多轮收敛。

## 新提交回归

在 Ubuntu 测试副本以 `make build scheduler=mfq`、`make fs` 和 `make run scheduler=mfq CPUS=1` 构建启动，运行 `schedbench weight 0 10 1000` 并保留串口日志。用 `docs/experiment/scripts/analyze_schedbench_logs.py` 复算 `weight_cpu_ratio` 和 `weight_theoretical_ratio`。如需测严格同级稳态份额，在双方均于 Q3 持续就绪的区间按相同起止时刻计算 CPU 时间增量。重新入队前结算的改动已通过两种模式的宿主机 C 语法检查，仍待对新提交进行 RISC-V 构建和单核、双核 QEMU 回归。
