"""schedbench 扩展性能指标，基于工作进程原始统计计算。"""

METRIC_FIELDS = [
    "p95_response",
    "throughput_workers_per_tick",
    "jain_cpu",
    "jain_weight_normalized",
    "weight_lo_share",
    "weight_hi_share",
    "weight_lo_theory_share",
    "weight_hi_theory_share",
    "weight_lo_error_pp",
    "weight_hi_error_pp",
    "weight_ratio_error_pct",
]


def p95(values):
    if not values:
        return ""
    values = sorted(values)
    index = (95 * len(values) + 99) // 100 - 1
    return values[index]


def jain(values):
    if not values or not any(values):
        return ""
    return round(
        sum(values) ** 2 /
        (len(values) * sum(x * x for x in values)), 6
    )


def nice_weight(nice):
    return round(1024 * 1.25 ** (-nice))


def summarize_metrics(workers, scenario, elapsed):
    out = dict.fromkeys(METRIC_FIELDS, "")

    if not workers:
        return out

    cpu = [r["cpu"] for r in workers]
    total = sum(cpu)
    elapsed = int(elapsed)

    out["p95_response"] = p95(
        [r["response"] for r in workers]
    )

    if elapsed > 0:
        out["throughput_workers_per_tick"] = round(
            len(workers) / elapsed, 6
        )

    if scenario in ("cpu", "fair", "weight", "stress"):
        out["jain_cpu"] = jain(cpu)

    if scenario in ("fair", "weight"):
        out["jain_weight_normalized"] = jain([
            r["cpu"] / nice_weight(r["nice"])
            for r in workers
        ])

    if scenario == "weight" and len(workers) == 2 and total > 0:
        roles = {r["role"]: r for r in workers}
        lo = roles["nice_lo"]
        hi = roles["nice_hi"]

        wl = nice_weight(lo["nice"])
        wh = nice_weight(hi["nice"])

        al = lo["cpu"] / total
        ah = hi["cpu"] / total
        tl = wl / (wl + wh)
        th = wh / (wl + wh)

        out.update({
            "weight_lo_share": round(al, 6),
            "weight_hi_share": round(ah, 6),
            "weight_lo_theory_share": round(tl, 6),
            "weight_hi_theory_share": round(th, 6),
            "weight_lo_error_pp": round(100 * (al - tl), 6),
            "weight_hi_error_pp": round(100 * (ah - th), 6),
        })

        if hi["cpu"] > 0:
            theory = wl / wh
            actual = lo["cpu"] / hi["cpu"]
            out["weight_ratio_error_pct"] = round(
                100 * (actual / theory - 1), 6
            )

    return out
