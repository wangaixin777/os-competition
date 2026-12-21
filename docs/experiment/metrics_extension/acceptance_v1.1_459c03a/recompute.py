#!/usr/bin/env python3
"""Recompute the 12.21 v1.1 runtime acceptance from archived logs."""
import argparse
import csv
import math
import re
import statistics
from pathlib import Path

HERE = Path(__file__).resolve().parent
RAW = HERE.parent.parent / "raw_data" / HERE.name
BAD = re.compile(r"panic:|unexpected scause|SOME TESTS FAILED|status=FAIL", re.I)
WORKER = re.compile(r"SBENCH WORKER pid=(\d+) role=(\w+) nice=(-?\d+)")
CSTAT = re.compile(r"CSTAT pid=(\d+) name=schedbench wait=(\d+) response=(\d+) turnaround=(\d+) cpu=(\d+) dispatches=(\d+)")

def write_csv(path, rows):
    with path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)

def require(ok, msg):
    if not ok:
        raise ValueError(msg)

def jain(values):
    return sum(values)**2 / (len(values)*sum(x*x for x in values))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--raw-dir", type=Path, default=RAW)
    ap.add_argument("--out-dir", type=Path, default=HERE)
    args = ap.parse_args()
    raw, out = args.raw_dir, args.out_dir
    with (raw / "summary.csv").open(newline="", encoding="utf-8") as f:
        runs = list(csv.DictReader(f))
    require(len(runs) == 10 and len({r["case"] for r in runs}) == 10, "Expected 10 unique cases")
    require("source_commit=459c03ac902e97b10093550df08bcd001940f1d8" in (raw/"environment.txt").read_text(), "Wrong source commit")
    workers, result = [], []
    for row in runs:
        name, cmd, mode = row["case"], row["command"], row["scheduler"]
        s = (raw / (name+".txt")).read_bytes().decode("utf-8", errors="replace")
        require(row["result"] == "PASS" and not BAD.search(s), name+" failed")
        require(("Using scheduler: Round-Robin" if mode == "rr" else "Using scheduler: Multi-Level Feedback Queue") in s, name+" scheduler")
        require(re.search(r"Platform HART Count\s*:\s*"+row["cpus"]+r"\b", s), name+" HART count")
        require(("MFQ queue checks enabled" in s) == (row["mfq_check"] == "1"), name+" self-check mismatch")
        hart1 = "NA" if row["cpus"] == "1" else ("CONFIRMED" if "hart 1 init done" in s and "hart 0 init done" in s else "NOT_CONFIRMED")
        require(hart1 == row["hart1"], name+" HART evidence mismatch")
        summary = dict(row, elapsed_ticks="", total_cpu="", mean_wait="", mean_response="", p95_response="", mean_turnaround="", mean_dispatches="", min_cpu="", max_cpu="", jain="", jain_weight_normalized="", weight_cpu_ratio="", weight_theoretical_ratio="", weight_ratio_error_pct="", yielder_share="")
        if cmd.startswith("schedbench "):
            scenario = cmd.split()[1]
            declarations = WORKER.findall(s)
            ids = {int(p): (role, int(nice)) for p,role,nice in declarations}
            expected = 2 if scenario in ("weight","yieldgame") else int(cmd.split()[2])
            require(len(declarations) == len(ids) == expected == int(row["workers"]), name+" worker count")
            matches = [tuple(map(int,m)) for m in CSTAT.findall(s) if int(m[0]) in ids]
            stat = {m[0]: m[1:] for m in matches}
            require(len(matches) == len(stat) == expected and stat.keys() == ids.keys(), name+" CSTAT mismatch")
            rm = re.search(r"SBENCH RESULT scenario="+scenario+r"[^\r\n]*status=PASS[^\r\n]*elapsed_ticks=(\d+)", s)
            require(rm is not None, name+" result marker")
            cp = [stat[p][3] for p in sorted(ids)]
            total = sum(cp)
            require(total > 0, name+" CPU total")
            for p in sorted(ids):
                w,resp,t,c,d = stat[p]
                role,nice = ids[p]
                workers.append(dict(case=name,pid=p,role=role,nice=nice,wait=w,response=resp,turnaround=t,cpu=c,dispatches=d,cpu_share=round(c/total,6)))
            vals = list(stat.values())
            responses = sorted(v[1] for v in vals)
            summary.update(elapsed_ticks=int(rm[1]),total_cpu=total,mean_wait=round(statistics.mean(v[0] for v in vals),6),
                           mean_response=round(statistics.mean(responses),6),p95_response=responses[math.ceil(.95*expected)-1],
                           mean_turnaround=round(statistics.mean(v[2] for v in vals),6),mean_dispatches=round(statistics.mean(v[4] for v in vals),6),
                           min_cpu=min(cp),max_cpu=max(cp),jain=round(jain(cp),6))
            role_cpu = {ids[p][0]:stat[p][3] for p in ids}
            if scenario=="weight":
                require({x[1] for x in ids.values()} == {0,10}, name+" nice")
                ratio=role_cpu["nice_lo"]/role_cpu["nice_hi"]
                theory=1024/110
                summary.update(jain_weight_normalized=round(jain([role_cpu["nice_lo"]/1024,role_cpu["nice_hi"]/110]),6),
                               weight_cpu_ratio=round(ratio,6),weight_theoretical_ratio=round(theory,6),
                               weight_ratio_error_pct=round((ratio/theory-1)*100,6))
            if scenario=="yieldgame":
                summary["yielder_share"]=round(role_cpu["yielder"]/total,6)
        else:
            marker={"ls":"README.md","usertests preempt":"ALL TESTS PASSED","statcollect":"STAT RESULT: PASS"}[cmd]
            require(marker in s, name+" missing marker")
        result.append(summary)
    require(len(workers)==57, "Expected 57 worker records")
    for label in ("rr","mfq","mfq_checked"):
        b=(raw/(label+"_build.txt")).read_bytes().decode(errors="replace")
        fs=(raw/(label+"_filesystem.txt")).read_bytes().decode(errors="replace")
        require(not re.search(r"\berror:",b,re.I),label+" compiler error")
        require(re.search(r"^README\s+\d+",fs,re.M|re.I) and re.search(r"^README\s+md\s+\d+",fs,re.M|re.I) and "Directory for ::/bin" in fs,label+" filesystem listing")
    out.mkdir(parents=True,exist_ok=True)
    write_csv(out/"worker_metrics.csv",workers)
    write_csv(out/"run_summary.csv",result)
    report="10/10 runtime cases; 57/57 declared worker CSTAT records independently verified.\n"
    report+="Build logs: no compiler error markers. Runtime logs: no panic or FAIL markers.\n"
    report+="C filesystem method: mtools. Standard make fs not run by C (see A's separate logs).\n"
    report+="CPUS=2 configured cases passed; both harts initialized in one run: NOT_CONFIRMED.\n"
    (out/"validation_report.txt").write_text(report,encoding="utf-8")
    print(report,end="")
if __name__=="__main__":
    main()
