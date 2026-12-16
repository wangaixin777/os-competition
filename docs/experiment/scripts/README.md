# 调度实验数据处理与复算说明

## 实验数据

- RR/MFQ 两种调度模式
- CPU、I/O、长短混合三类负载
- 每种组合重复3轮
- 共18项负载实验、72条工作进程记录
- 正式实验日志位于 raw_data/formal/
- Aging专项日志独立保存，不计入72条负载记录

## 已验证的Python环境

- Python 3.12.3
- Matplotlib 3.6.3
- NumPy 1.26.4

依赖版本记录于 requirements.txt。

## 一键复算

在仓库根目录执行：

bash docs/experiment/scripts/reproduce.sh

也可以指定输出目录：

bash docs/experiment/scripts/reproduce.sh /tmp/mfq-reproduce

## 输出文件

summary/：
- worker_metrics.csv
- run_summary.csv
- comparison_summary.csv
- validation_report.txt

figures/：
- comparison_wait.png
- comparison_response.png
- comparison_turnaround.png
- comparison_dispatches.png

## 数据处理说明

分析脚本从正式日志提取CSTAT记录，
排除测试父进程，按照负载类型、调度模式、
实验轮次和任务类型进行统计。

图表脚本根据comparison_summary.csv生成性能对比图。

## 数据版本说明

三轮实验数据于2026年12月16日完成整理与复算。

第一轮RR CPU正式记录采用OpenSBI v1.3复测日志。
原OpenSBI v0.9日志保留于raw_data/debug/，
复测前后工作进程统计结果一致。

正式归档日志均记录单HART及OpenSBI v1.3。

本批次与12月13日历史单轮基准实验区分保存。
实验运行时的完整源码版本仍需结合团队记录确认。

18/18通过表示实验数据结构校验通过，
不代表整个操作系统的最终验收通过。
