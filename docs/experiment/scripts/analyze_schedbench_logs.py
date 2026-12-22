#!/usr/bin/env python3
"""解析 schedbench 日志（SBENCH 标记 + CSTAT），输出逐进程与每轮汇总 CSV，并做完整性校验。

独立于 analyze_scheduler_logs.py（后者锁定 18 项正式实验、按固定文件清单解析），
本脚本面向测试验收组创新实验（schedbench 的 cpu/io/mixed/fair/weight/yieldgame/stress 场景），
由日志内容自描述，不依赖硬编码场景清单，且不改动任何历史数据。

用法：
  python3 analyze_schedbench_logs.py --logs <目录或文件...> --out-dir <目录> [--cpus 1]

校验项：
  - 调度模式标识、HART 数量
  - SBENCH START 是否配对 SBENCH RESULT（测试未完成）
  - RESULT 状态是否为 PASS（测试失败/异常）
  - 每个 SBENCH WORKER 是否恰好有一条 CSTAT（缺失字段/漏统计）
  - 同一 run 内 PID 是否重复（重复 PID）
  - CSTAT 字段是否完整
"""

import argparse
import csv
import re
import statistics
from pathlib import Path
from collections import defaultdict
from schedbench_metrics import METRIC_FIELDS, summarize_metrics

# 日志标记正则
RE_SCHED = re.compile(r"\[sched\] Using scheduler:\s*(.*)")
RE_HART = re.compile(r"Platform HART Count\s*:\s*(\d+)")
RE_START = re.compile(r"SBENCH START scenario=(\S+)(.*)")
RE_WORKER = re.compile(r"SBENCH WORKER pid=(\d+) role=(\S+) nice=(-?\d+)")
RE_RESULT = re.compile(
    r"SBENCH RESULT scenario=(\S+).*?status=(\S+).*?elapsed_ticks=(\d+)")
RE_CSTAT = re.compile(
    r"CSTAT pid=(\d+) name=(\S+) wait=(\d+) response=(\d+) "
    r"turnaround=(\d+) cpu=(\d+) dispatches=(\d+)")


def kv_pairs(tail):
    """把 ' key=val key=val ...' 解析成 dict。"""
    out = {}
    for m in re.finditer(r"([A-Za-z_]\w*)=([^\s]+)", tail):
        out[m.group(1)] = m.group(2)
    return out


def parse_log(path, expect_cpus, errors, workers_rows, run_rows):
    text = path.read_bytes().decode("utf-8", errors="replace")

    sched_m = RE_SCHED.search(text)
    scheduler = sched_m.group(1).strip() if sched_m else "UNKNOWN"
    if not sched_m:
        errors.append(f"{path.name}：未检测到调度模式标识 [sched]")

    hart_m = RE_HART.search(text)
    hart = int(hart_m.group(1)) if hart_m else None
    if hart is None:
        errors.append(f"{path.name}：未检测到 Platform HART Count")
    elif expect_cpus is not None and hart != expect_cpus:
        errors.append(f"{path.name}：HART 数量为 {hart}，预期 {expect_cpus}")

    # 按 pid 收集 CSTAT（pid -> CSTAT 列表，用于重复检测）
    cstat_by_pid = defaultdict(list)
    for m in RE_CSTAT.finditer(text):
        cstat_by_pid[int(m.group(1))].append(m)

    # 按出现顺序切分 run
    lines = text.splitlines()
    current = None  # dict(start=..., params=..., workers=[])
    run_counter = defaultdict(int)

    def flush_run():
        nonlocal current
        if current is None:
            return
        start, params, workers = current["start"], current["params"], current["workers"]
        scenario = start.group(1)
        run_counter[scenario] += 1
        seq = run_counter[scenario]
        run_id = f"{scenario}#{seq}"

        run_error_start = len(errors)
        # 结果行
        result = current.get("result")
        if result is None:
            errors.append(f"{path.name}：{run_id} 缺少 SBENCH RESULT（测试未完成）")
            current = None
            return
        status = result.group(2)
        elapsed = result.group(3)

        if status != "PASS":
            errors.append(f"{path.name}：{run_id} 状态为 {status}（未通过）")

        # 从START参数确定预期工作进程数量
        try:
            expected_workers = (
                4 if scenario == "mixed" else
                2 if scenario == "weight" else
                int(params["workers"])
            )
        except (KeyError, ValueError):
            expected_workers = 0

        if expected_workers <= 0:
            errors.append(f"{path.name}：{run_id} 工作进程参数无效")

        if len(workers) != expected_workers:
            errors.append(
                f"{path.name}：{run_id} WORKER数量 "
                f"{len(workers)}/{expected_workers}")

        if result.group(1) != scenario:
            errors.append(f"{path.name}：{run_id} START/RESULT场景不一致")

        # 工作进程 CSTAT 匹配
        seen_pid = set()
        matched = []
        for (pid, role, nice) in workers:
            if pid in seen_pid:
                errors.append(f"{path.name}：{run_id} 存在重复 worker pid={pid}")
            seen_pid.add(pid)

            cstats = cstat_by_pid[pid]
            if len(cstats) == 0:
                errors.append(f"{path.name}：{run_id} worker pid={pid} 缺少 CSTAT")
                continue
            if len(cstats) > 1:
                errors.append(f"{path.name}：{run_id} worker pid={pid} 出现 {len(cstats)} 条 CSTAT（重复）")
                continue
            m = cstats[0]
            matched.append({
                "pid": pid,
                "role": role,
                "nice": nice,
                "name": m.group(2),
                "wait": int(m.group(3)),
                "response": int(m.group(4)),
                "turnaround": int(m.group(5)),
                "cpu": int(m.group(6)),
                "dispatches": int(m.group(7)),
            })

        # 检测整个文件里重复的 CSTAT pid（跨 run 的同名重复）
        # （已在上面的 len>1 中覆盖，这里不再重复）

        total_cpu = sum(r["cpu"] for r in matched)

        for r in matched:
            r["cpu_share"] = round(r["cpu"] / total_cpu, 4) if total_cpu else ""

        def avg(key):
            vals = [r[key] for r in matched]
            return round(statistics.mean(vals), 2) if vals else ""

        weight_ratio = ""
        weight_theory = ""
        if scenario == "weight":
            by_role = {r["role"]: r for r in matched}
            lo = by_role.get("nice_lo")
            hi = by_role.get("nice_hi")
            if len(matched) != 2 or lo is None or hi is None:
                errors.append(f"{path.name}：{run_id} 缺少权重份额所需的两个角色")
            elif not (-20 <= lo["nice"] <= 19 and -20 <= hi["nice"] <= 19):
                errors.append(f"{path.name}：{run_id} Nice 值越界")
            else:
                lo_weight = round(1024 * 1.25 ** (-lo["nice"]))
                hi_weight = round(1024 * 1.25 ** (-hi["nice"]))
                weight_theory = round(lo_weight / hi_weight, 4)
                if hi["cpu"] > 0:
                    weight_ratio = round(lo["cpu"] / hi["cpu"], 4)

        if len(matched) != expected_workers:
            errors.append(f"{path.name}：{run_id} CSTAT数量不完整")

        if any(not -20 <= r["nice"] <= 19 for r in matched):
            errors.append(f"{path.name}：{run_id} Nice值越界")

        if len(errors) != run_error_start:
            current = None
            return

        for r in matched:
            workers_rows.append({
                "scheduler": scheduler,
                "file": path.name,
                "run": run_id,
                "scenario": scenario,
                **r,
            })

        run_rows.append({
            "scheduler": scheduler,
            "file": path.name,
            "run": run_id,
            "scenario": scenario,
            "workers": len(matched),
            "expected_workers": expected_workers,
            "elapsed_ticks": elapsed,
            "mean_wait": avg("wait"),
            "mean_response": avg("response"),
            "mean_turnaround": avg("turnaround"),
            "mean_cpu": avg("cpu"),
            "mean_dispatches": avg("dispatches"),
            "weight_cpu_ratio": weight_ratio,
            "weight_theoretical_ratio": weight_theory,
            **summarize_metrics(matched, scenario, elapsed),
        })


        current = None

    for line in lines:
        m_start = RE_START.search(line)
        if m_start:
            flush_run()
            params = kv_pairs(m_start.group(2))
            current = {"start": m_start, "params": params, "workers": []}
            continue

        if current is None:
            continue

        m_worker = RE_WORKER.search(line)
        if m_worker:
            current["workers"].append(
                (int(m_worker.group(1)), m_worker.group(2), int(m_worker.group(3))))
            continue

        m_result = RE_RESULT.search(line)
        if m_result:
            current["result"] = m_result
            flush_run()
            continue

    # 若文件以 START 结尾而没有 RESULT（正常不会，因为 flush 在上面处理了 result 行）
    if current is not None:
        flush_run()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--logs", nargs="+", required=True,
                    help="日志目录或日志文件（目录递归 *.txt）")
    ap.add_argument("--out-dir", type=Path, required=True)
    ap.add_argument("--cpus", type=int, default=1,
                    help="期望的 HART 数量（默认 1）")
    args = ap.parse_args()

    files = []
    for item in args.logs:
        p = Path(item)
        if p.is_dir():
            files.extend(sorted(p.rglob("*.txt")))
        elif p.is_file():
            files.append(p)
        else:
            raise SystemExit(f"路径不存在：{item}")

    if not files:
        raise SystemExit("未找到任何日志文件")

    errors = []
    workers_rows = []
    run_rows = []

    for f in files:
        parse_log(f, args.cpus, errors, workers_rows, run_rows)

    # 写 CSV
    args.out_dir.mkdir(parents=True, exist_ok=True)

    def save_csv(name, rows, fields):
        with open(args.out_dir / name, "w", newline="", encoding="utf-8-sig") as fh:
            w = csv.DictWriter(fh, fieldnames=fields)
            w.writeheader()
            w.writerows(rows)

    save_csv("schedbench_worker_metrics.csv", workers_rows, [
        "scheduler", "file", "run", "scenario", "role", "nice",
        "pid", "name", "wait", "response", "turnaround", "cpu",
        "cpu_share", "dispatches",
    ])
    save_csv("schedbench_run_summary.csv", run_rows, [
        "scheduler", "file", "run", "scenario", "workers",
        "expected_workers", "elapsed_ticks", "mean_wait", "mean_response",
        "mean_turnaround", "mean_cpu", "mean_dispatches",
        "weight_cpu_ratio", "weight_theoretical_ratio",
        *METRIC_FIELDS,
    ])

    report = [
        "schedbench 创新实验日志解析报告",
        "=" * 40,
        f"日志文件数：{len(files)}",
        f"有效 run 数：{len(run_rows)}",
        f"工作进程记录：{len(workers_rows)} 条",
        "",
    ]
    if errors:
        report += ["发现的问题："] + errors
    else:
        report += ["最终结果：全部日志通过结构校验"]
    (args.out_dir / "schedbench_validation_report.txt").write_text(
        "\n".join(report), encoding="utf-8")

    print(f"日志文件数：{len(files)}")
    print(f"有效 run 数：{len(run_rows)}")
    print(f"工作进程记录：{len(workers_rows)} 条")
    print(f"问题数：{len(errors)}")
    for e in errors:
        print("ERROR:", e)
    print(f"输出目录：{args.out_dir}")
    return 1 if errors else 0


if __name__ == "__main__":
    raise SystemExit(main())
