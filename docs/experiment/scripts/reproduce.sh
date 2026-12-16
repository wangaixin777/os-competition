#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"

OUT="${1:-$(mktemp -d)}"

mkdir -p "$OUT/summary" "$OUT/figures"

python3 "$SCRIPT_DIR/analyze_scheduler_logs.py" \
    --out-dir "$OUT/summary"

python3 "$SCRIPT_DIR/plot_scheduler.py" \
    --source "$OUT/summary/comparison_summary.csv" \
    --out-dir "$OUT/figures"

echo "========== 实验数据复算完成 =========="
echo "输出目录：$OUT"
