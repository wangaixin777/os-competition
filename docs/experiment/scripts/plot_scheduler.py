import csv
import argparse
import matplotlib.pyplot as plt
from pathlib import Path
import numpy as np

BASE = Path(__file__).resolve().parents[1]

parser = argparse.ArgumentParser()
parser.add_argument(
    "--source", type=Path,
    default=BASE / "summary/comparison_summary.csv"
)
parser.add_argument(
    "--out-dir", type=Path,
    default=BASE / "figures"
)
args = parser.parse_args()

source = args.source
out = args.out_dir
out.mkdir(parents=True, exist_ok=True)

with open(source, encoding="utf-8-sig") as f:
    rows = list(csv.DictReader(f))

categories = [
    ("CPU", "worker", "CPU"),
    ("IO", "worker", "I/O"),
    ("MIXED", "long", "Mixed-Long"),
    ("MIXED", "short", "Mixed-Short")
]

metrics = [
    ("mean_wait", "Average Waiting Time", "Ticks",
     "comparison_wait.png"),

    ("mean_response", "Average Response Time", "Ticks",
     "comparison_response.png"),

    ("mean_turnaround", "Average Turnaround Time", "Ticks",
     "comparison_turnaround.png"),

    ("mean_dispatches", "Average Dispatches", "Times",
     "comparison_dispatches.png")
]

x = np.arange(len(categories))
width = 0.36

for metric, title, ylabel, filename in metrics:

    rr = []
    mfq = []

    for workload, role, label in categories:

        matched = [
            r for r in rows
            if r["workload"] == workload
            and r["role"] == role
        ]

        for scheduler, target in [
            ("RR", rr),
            ("MFQ", mfq)
        ]:
            result = [
                r for r in matched
                if r["scheduler"] == scheduler
            ]

            if len(result) != 1:
                raise ValueError(
                    f"缺少数据：{scheduler} {workload} {role}"
                )

            target.append(float(result[0][metric]))

    fig, ax = plt.subplots(figsize=(10, 6))

    ax.bar(x - width/2, rr, width, label="RR")
    ax.bar(x + width/2, mfq, width, label="MFQ")

    ax.set_title(title, fontsize=15)
    ax.set_ylabel(ylabel)
    ax.set_xticks(x)
    ax.set_xticklabels(
        [item[2] for item in categories]
    )

    ax.legend()
    ax.grid(axis="y", linestyle="--", alpha=0.3)

    fig.tight_layout()
    fig.savefig(out / filename, dpi=200)
    plt.close(fig)

    print("已生成：", out / filename)

print("\n四张性能对比图全部生成完成！")
