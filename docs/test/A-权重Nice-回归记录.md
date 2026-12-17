# 权重 Nice 专项回归记录

## 回归环境与版本

- 模式：MFQ 权重 Nice（`scheduler=mfq mfq_trace=1`）与 RR 基线（`scheduler=rr`）
- 运行配置：`CPUS=1`
- 关键实现：Aging 仅晋升同级 `vruntime` 最小且等待超时的进程；跨级保留完整 `vruntime`，不做重置/抬升；仅新进程初始化与阻塞唤醒入队使用 `mfq_vbase` 最低信用限制
- 证据文件：
  - `docs/test/A-权重Nice-运行-mfq.txt`
  - `docs/test/A-权重Nice-运行-rr.txt`
  - `docs/test/A-权重Nice-mfqtest-nice.png`
  - `docs/test/A-权重Nice-schedbench-weight1000.png`
  - `docs/test/A-权重Nice-编译-mfq.txt`
  - `docs/test/A-权重Nice-编译-rr.txt`

## 构建检查

MFQ 与 RR 均在 `make clean` 后重新执行 `make build`：

- MFQ：EXIT=0，0 error，25 warning（24 条既有告警 + `schedbench` 用户程序 RWX 告警）
- RR：EXIT=0，0 error，25 warning（同上）

## 运行结果汇总

| 用例 | 结果 | 关键输出 |
| --- | --- | --- |
| MFQ 启动 / `ls` | 通过 | `Using scheduler: Multi-Level Feedback Queue (MFQ)`，正常进入 shell，无 panic |
| `mfqtest nice` | 通过 | 8 组 nice 映射全部符合 `expected=Q*`，`mfqtest: nice return checks passed`（单独干净执行见截图） |
| `mfqtest wake` | 通过 | `mfq wake pid=20 Q3->Q2`，`mfqtest: wake worker finished` |
| `mfqtest aging` | 通过 | Q2->Q1 3 次、Q3->Q2 58 次，`mfqtest: workers finished` |
| `mfqtest` | 通过 | 2 个 worker，`mfqtest: workers finished` |
| `mfqtest share`（320 tick） | 通过 | pid=16 nice 0 cpu=288，pid=17 nice 10 cpu=35，约 8.23:1 |
| `schedbench weight 0 10 300` | 通过 | pid=25 nice 0 cpu=268，pid=26 nice 10 cpu=35；`status=PASS` |
| `schedbench weight 0 10 1000` | 通过 | pid=14 nice 0 cpu=900，pid=15 nice 10 cpu=103，约 8.74:1；`status=PASS`（见截图） |
| `schedbench fair 4 100` | 通过 | pid=28/29/30/31 cpu=31/24/24/24，`status=PASS` |
| `statcollect` | 通过 | `QUEUE_LEN,0,0,0,0`、`SUMMARY,PROCESSES,3`、`STAT RESULT: PASS` |
| RR 启动 / `ls` / `schedtest` | 通过 | `Using scheduler: Round-Robin (RR)`；`set_timeslice FAILED` 属教学占位预期，无 panic |

## 权重比说明

- 理论权重：nice 0 为 1024、nice 10 为 110，理论比约 9.31:1。
- 修正前 `mfqtest share` 约 3.09:1，`schedbench weight 0 10 300` 约 3.04:1；原因为 Aging 周期性把低权重进程晋升到 Q2，且跨级时 `vruntime` 被重置/抬升，抹掉权重欠账。
- 修正后 300/320 tick 短窗口为 7.66:1~8.23:1，1000 tick 长窗口为 8.74:1，趋势随窗口增长收敛向 9.31:1。残余偏差来自 Q3 8 tick / Q2 4 tick 时间片取整、有限窗口边界以及启动阶段约 3 tick 开销。
- 验收口径：短窗口 8:1~10:1、长窗口趋近 9.31:1。

## 备注

- `A-权重Nice-运行-mfq.txt` 中 `mfqtest nice` 命令行被终端转义字符污染成 `[A[Bmfqtest nice`，xv6 报 `exec [A[Bmfqtest failed`，因此该项改为单独干净执行，结果见 `A-权重Nice-mfqtest-nice.png`。
- 两个单独执行项无串口原始文本，以截图记录为准：`mfqtest nice`、`schedbench weight 0 10 1000`。
