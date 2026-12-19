"""Independently reproduce the CSTAT-based fairness summary from archived raw logs."""
import csv
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent
RAW = HERE.parent.parent / "raw_data" / HERE.name

def main():
    records = []
    for suite in sorted(RAW.iterdir()):
        if not suite.is_dir():
            continue
        meta = HERE / suite.name
        manifest = json.loads((meta / "manifest.json").read_text(encoding="utf-8"))
        summary = json.loads((meta / "summary.json").read_text(encoding="utf-8"))
        with (meta / "schedbench_worker_metrics.csv").open(encoding="utf-8-sig", newline="") as f:
            parsed = list(csv.DictReader(f))
        assert summary["state"] == "PASS"
        for case in summary["cases"]:
            data = (suite / case["log"]).read_bytes().decode("utf-8", "replace").replace("\x00","")
            workers = re.findall(r"SBENCH WORKER pid=(\d+) role=(\S+) nice=(-?\d+)", data)
            cstats = {}
            for line in re.findall(r"^CSTAT pid=.*$", data, re.M):
                fields = dict(re.findall(r"(\w+)=(\S+)",line))
                pid = fields["pid"]
                assert pid not in cstats
                cstats[pid] = fields
            result = re.search(r"SBENCH RESULT scenario=(\w+) workers=(\d+) status=PASS elapsed_ticks=(\d+)",data)
            assert result and len(workers) == int(result[2])
            assert len({p for p,_,_ in workers}) == len(workers)
            assert case["state"] == "VALIDATED"
            assert not re.search(r"panic:|mfq check:|unexpected scause",data,re.I)
            harts = re.search(r"Platform HART Count\s*:\s*(\d+)",data)
            assert harts and int(harts[1]) == manifest["cpus"]
            check = "[sched] MFQ queue checks enabled" in data
            assert check == bool(manifest["mfq_check"])
            initialized = sorted(set(re.findall(r"hart (\d+) init done",data)))
            expected = {r["pid"]:r for r in parsed if r["file"]==case["log"]}
            assert set(expected) == {p for p,_,_ in workers}
            vals = []
            roles = {}
            for pid,role,nice in workers:
                row = cstats[pid]
                assert expected[pid]["role"] == role and expected[pid]["nice"] == nice
                for key in ("cpu","wait","response","turnaround","dispatches"):
                    assert int(row[key]) == int(expected[pid][key])
                vals.append(int(row["cpu"]))
                roles[role] = row
            total = sum(vals)
            jain = total**2/(len(vals)*sum(v*v for v in vals)) if total else ""
            yielder = roles.get("yielder",{})
            cpu = roles.get("cpu",{})
            records.append(dict(suite=suite.name,case=case["case"],file=case["log"],
                configured_harts=int(harts[1]),initialized_harts=";".join(initialized),
                mfq_check=int(check),workers=len(vals),elapsed_ticks=int(result[3]),
                cpu_ticks_total=total,cpu_ticks_min=min(vals),cpu_ticks_max=max(vals),
                yielder_ticks=yielder.get("cpu",""),cpu_worker_ticks=cpu.get("cpu",""),
                yielder_share=round(int(yielder["cpu"])/total,8) if yielder and total else "",
                yielder_dispatches=yielder.get("dispatches",""),cpu_worker_dispatches=cpu.get("dispatches",""),
                jain_cpu=round(jain,8) if jain!="" else "",status="PASS"))
    assert len(records)==11 and sum(r["workers"] for r in records)==196
    out = HERE / "independent_metrics.csv"
    with out.open("w",encoding="utf-8-sig",newline="") as f:
        w=csv.DictWriter(f,fieldnames=list(records[0])); w.writeheader(); w.writerows(records)
    print("11 runs; 196 worker records independently checked. Output:",out)

if __name__=="__main__":
    main()
