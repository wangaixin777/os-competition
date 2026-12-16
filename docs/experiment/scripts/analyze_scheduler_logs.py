import csv
import argparse
import re
import statistics
from pathlib import Path
from collections import defaultdict

BASE = Path(__file__).resolve().parents[1]

parser = argparse.ArgumentParser()
parser.add_argument("--out-dir", type=Path, default=BASE / "summary")
args = parser.parse_args()

specs = [
    ("RR", 1, "CPU", "raw_data/formal/round1/rr_cpu_500.txt"),
    ("RR", 1, "IO", "raw_data/formal/round1/rr_io_final.txt"),
    ("RR", 1, "MIXED", "raw_data/formal/round1/rr_mixed_final.txt"),

    ("MFQ", 1, "CPU", "raw_data/formal/round1/mfq_cpu_500_final.txt"),
    ("MFQ", 1, "IO", "raw_data/formal/round1/mfq_io_final.txt"),
    ("MFQ", 1, "MIXED", "raw_data/formal/round1/mfq_mixed_final.txt"),

    ("RR", 2, None, "raw_data/formal/round2/rr_round2.txt"),
    ("RR", 3, None, "raw_data/formal/round3/rr_round3.txt"),

    ("MFQ", 2, None, "raw_data/formal/round2/mfq_round2.txt"),
    ("MFQ", 3, None, "raw_data/formal/round3/mfq_round3.txt"),
]

pattern = re.compile(
    r"CSTAT pid=(\d+) name=(\S+) wait=(\d+) "
    r"response=(\d+) turnaround=(\d+) cpu=(\d+) dispatches=(\d+)"
)

raw_rows = []
run_rows = []
errors = []

def avg(values):
    return round(statistics.mean(values), 2) if values else ""

for scheduler, round_no, only_workload, filename in specs:

    path = BASE / filename

    if not path.exists():
        errors.append(f"文件不存在：{filename}")
        continue

    text = path.read_bytes().decode("utf-8", errors="replace")

    expected_scheduler = (
        "Round-Robin (RR)" if scheduler == "RR"
        else "Multi-Level Feedback Queue (MFQ)"
    )

    if expected_scheduler not in text:
        errors.append(f"{filename}：调度模式不匹配")

    hart = re.search(r"Platform HART Count\s*:\s*(\d+)", text)

    if not hart or int(hart.group(1)) != 1:
        errors.append(f"{filename}：CPU核心数不是1或无法确认")

    groups = {"CPU": [], "IO": [], "MIXED": []}
    statuses = {}
    elapsed = {}
    current = None

    for line in text.splitlines():

        if "CLOAD START mode=cpu" in line:
            current = "CPU"

        elif "CLOAD START mode=io" in line:
            current = "IO"

        elif "mfqtest: mixed long=" in line:
            current = "MIXED"

        if current is None:
            continue

        m = pattern.search(line)

        if m:
            groups[current].append({
                "pid": int(m.group(1)),
                "name": m.group(2),
                "wait": int(m.group(3)),
                "response": int(m.group(4)),
                "turnaround": int(m.group(5)),
                "cpu": int(m.group(6)),
                "dispatches": int(m.group(7)),
            })

        result = re.search(
            r"CLOAD RESULT mode=(cpu|io).*?elapsed_ticks=(\d+).*?status=(PASS|FAILED)",
            line
        )

        if result:
            workload = result.group(1).upper()
            elapsed[workload] = int(result.group(2))
            statuses[workload] = result.group(3)

        if current == "MIXED" and "mfqtest: mixed workers finished" in line:
            statuses["MIXED"] = "PASS"

    expected = (
        {only_workload}
        if only_workload
        else {"CPU", "IO", "MIXED"}
    )

    for workload in ("MIXED", "IO", "CPU"):
        if workload not in expected:
            continue

        records = groups[workload]

        if len(records) != 5:
            errors.append(
                f"{filename}：{workload} CSTAT数量为{len(records)}，预期5"
            )
            continue

        if statuses.get(workload) != "PASS":
            errors.append(f"{filename}：{workload}未通过")

        # 主进程PID小于其fork出的工作进程PID
        parent_pid = min(r["pid"] for r in records)

        workers = [
            r for r in records
            if r["pid"] != parent_pid
        ]

        if len(workers) != 4:
            errors.append(f"{filename}：工作进程数量不是4")
            continue

        # Mixed中周转时间最长的是长任务
        long_pid = (
            max(workers, key=lambda x: x["turnaround"])["pid"]
            if workload == "MIXED" else None
        )

        for r in workers:
            role = "worker"

            if workload == "MIXED":
                role = "long" if r["pid"] == long_pid else "short"

            raw_rows.append({
                "scheduler": scheduler,
                "round": round_no,
                "workload": workload,
                "role": role,
                **r
            })

        run_rows.append({
            "scheduler": scheduler,
            "round": round_no,
            "workload": workload,
            "workers": len(workers),
            "elapsed_ticks": elapsed.get(workload, ""),
            "mean_wait": avg([r["wait"] for r in workers]),
            "mean_response": avg([r["response"] for r in workers]),
            "mean_turnaround": avg([r["turnaround"] for r in workers]),
            "mean_cpu": avg([r["cpu"] for r in workers]),
            "mean_dispatches": avg([r["dispatches"] for r in workers]),
        })

# 检查18项测试是否齐全
counts = defaultdict(int)

for r in run_rows:
    counts[(r["scheduler"], r["workload"])] += 1

for scheduler in ("RR", "MFQ"):
    for workload in ("CPU", "IO", "MIXED"):
        if counts[(scheduler, workload)] != 3:
            errors.append(
                f"{scheduler} {workload}：完成轮数不是3"
            )

if len(run_rows) != 18:
    errors.append(f"有效测试数量为{len(run_rows)}，预期18")

# 生成目录
if len(raw_rows) != 72:
    errors.append(f"工作进程数量为{len(raw_rows)}，预期72")

if errors:
    raise SystemExit("\n".join(errors))

out = args.out_dir
out.mkdir(parents=True, exist_ok=True)

def save_csv(filename, rows, fields):
    with open(out / filename, "w", newline="", encoding="utf-8-sig") as f:
        writer = csv.DictWriter(f, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)

# 1. 原始工作进程数据
raw_fields = [
    "scheduler", "round", "workload", "role",
    "pid", "name", "wait", "response",
    "turnaround", "cpu", "dispatches"
]

save_csv("worker_metrics.csv", raw_rows, raw_fields)

# 2. 每轮实验汇总
run_fields = [
    "scheduler", "round", "workload", "workers",
    "elapsed_ticks", "mean_wait", "mean_response",
    "mean_turnaround", "mean_cpu", "mean_dispatches"
]

save_csv("run_summary.csv", run_rows, run_fields)

# 3. 三轮综合平均值
buckets = defaultdict(list)

for r in raw_rows:
    buckets[
        (r["scheduler"], r["workload"], r["role"])
    ].append(r)

summary_rows = []

for (scheduler, workload, role), records in sorted(buckets.items()):

    selected_runs = [
        r for r in run_rows
        if r["scheduler"] == scheduler
        and r["workload"] == workload
    ]

    summary_rows.append({
        "scheduler": scheduler,
        "workload": workload,
        "role": role,
        "rounds": len(set(r["round"] for r in records)),
        "samples": len(records),
        "mean_wait": avg([r["wait"] for r in records]),
        "mean_response": avg([r["response"] for r in records]),
        "mean_turnaround": avg([r["turnaround"] for r in records]),
        "mean_cpu": avg([r["cpu"] for r in records]),
        "mean_dispatches": avg([r["dispatches"] for r in records]),
        "mean_elapsed_ticks": avg([
            r["elapsed_ticks"] for r in selected_runs
            if r["elapsed_ticks"] != ""
        ])
    })

summary_fields = [
    "scheduler", "workload", "role", "rounds", "samples",
    "mean_wait", "mean_response", "mean_turnaround",
    "mean_cpu", "mean_dispatches", "mean_elapsed_ticks"
]

save_csv("comparison_summary.csv", summary_rows, summary_fields)

# 4. 生成校验报告
report = [
    "操作系统调度器正式实验数据校验",
    "=" * 45,
    f"有效测试数量：{len(run_rows)}/18",
    f"工作进程数据：{len(raw_rows)}条",
    ""
]

for r in run_rows:
    report.append(
        f"PASS | {r['scheduler']} | 第{r['round']}轮 | "
        f"{r['workload']} | workers={r['workers']}"
    )

if errors:
    report += ["", "发现的问题："] + errors
else:
    report += ["", "最终结果：全部18项实验数据通过结构校验"]

(out / "validation_report.txt").write_text(
    "\n".join(report), encoding="utf-8"
)

print("\n========== 数据整理结果 ==========")
print("有效测试数量：", len(run_rows), "/ 18")
print("工作进程数据：", len(raw_rows), "条")

print("\n========== 生成文件 ==========")

for name in (
    "worker_metrics.csv",
    "run_summary.csv",
    "comparison_summary.csv",
    "validation_report.txt"
):
    print(out / name)

if errors:
    print("\n========== 需要检查的问题 ==========")
    for e in errors:
        print("ERROR:", e)
else:
    print("\n全部18项实验数据通过结构校验！")
