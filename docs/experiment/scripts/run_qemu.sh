#!/usr/bin/env bash
# 测试验收组 QEMU 实验助手：每次启动执行一项测试。
# 用法：run_qemu.sh <logfile> <cpus> <boot_delay> <max_cmd_wait> <marker> <cmd>

set -uo pipefail

if [ $# -ne 6 ]; then
    echo "Usage: $0 <logfile> <cpus> <boot_delay> <max_cmd_wait> <marker> <cmd>" >&2
    exit 2
fi

LOGFILE="$1"
CPUS="$2"
BOOT_DELAY="$3"
MAX_WAIT="$4"
MARKER="$5"
CMD="$6"

if [ -s "$LOGFILE" ]; then
    echo "拒绝覆盖已有日志：$LOGFILE" >&2
    exit 2
fi

TOTAL_TIMEOUT=$((BOOT_DELAY + MAX_WAIT + 60))

{
    sleep "$BOOT_DELAY"
    printf '%s\n' "$CMD"

    for ((i=0;i<MAX_WAIT;i++)); do
        sleep 1
        if grep -aFq -- "$MARKER" "$LOGFILE" 2>/dev/null; then
            break
        fi
    done

    sleep 2
    printf '\001x'
    sleep 2
} | timeout -k 5s "$TOTAL_TIMEOUT" qemu-system-riscv64 \
    -machine virt -kernel target/kernel \
    -m 128M -nographic -smp "$CPUS" -bios default \
    -drive file=fs.img,if=none,format=raw,id=x0 \
    -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0 \
    > "$LOGFILE" 2>&1

rc=$?
echo "日志已写入：$LOGFILE"

if ! grep -aFq -- "$MARKER" "$LOGFILE"; then
    echo "未检测到实验完成标记" >&2
    exit 124
fi

exit "$rc"
