#!/usr/bin/env bash
# 检查 xv6-riscv 调度实验的构建与运行依赖
set -u

fail=0
check() {
  local name="$1"
  shift
  if "$@" >/dev/null 2>&1; then
    echo "[OK]   $name"
  else
    echo "[MISS] $name"
    fail=1
  fi
}

check "GNU Make" make --version
check "RISC-V GCC" riscv64-unknown-elf-gcc --version
check "RISC-V binutils" riscv64-unknown-elf-objcopy --version
check "QEMU riscv64" qemu-system-riscv64 --version
check "mkfs.vfat" mkfs.vfat --help

if command -v sudo >/dev/null 2>&1 && [ "$(id -u)" -ne 0 ]; then
  echo "[INFO] make fs 需要 sudo 挂载文件系统镜像（默认密码/权限按本机环境）"
fi

if [ "$fail" -ne 0 ]; then
  echo "存在缺失依赖，请先安装后重试。"
  exit 1
fi
echo "环境检查通过。"
