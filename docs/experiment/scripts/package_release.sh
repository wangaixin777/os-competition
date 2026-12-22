#!/usr/bin/env bash
# 生成竞赛提交用的两个完整工程目录：
#   release/题目工程/      基于 main-baseline 的起始工程
#   release/参考答案工程/  当前分支的参考实现与交付文档/实验数据
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
OUT="${1:-$ROOT/release}"
TASK="$OUT/题目工程"
REF="$OUT/参考答案工程"

rm -rf "$TASK" "$REF"
rm -f "$OUT/题目工程.zip" "$OUT/参考答案工程.zip"
mkdir -p "$TASK" "$REF"

# 题目工程：原生 Lab3 基线 + 原课程指导书
git -C "$ROOT" archive main-baseline \
  Makefile README README.md kernel xv6-user linker \
  "lab3-实验指导书-v2.md" "lab3实验指导书" "实验指导-v1.md" \
  | tar -x -C "$TASK"

# 参考答案工程：当前分支源码 + 设计/交付文档 + v1.1 五轮正式实验数据
# 赛题实验指导书 docx 由算法实验组单独交付，不打入参考工程包
tar -C "$ROOT" --exclude='docs/release/*.docx' -cf - \
  Makefile README.md kernel xv6-user linker docs \
  | tar -x -C "$REF"

# 环境辅助文件
cp "$ROOT/docs/release/环境依赖检查.sh" "$TASK/check_env.sh"
cp "$ROOT/docs/release/环境依赖检查.sh" "$REF/check_env.sh"
chmod +x "$TASK/check_env.sh" "$REF/check_env.sh"
cp "$ROOT/docs/release/实验环境与构建配置说明.md" "$TASK/环境与构建说明.md"
cp "$ROOT/docs/release/实验环境与构建配置说明.md" "$REF/环境与构建说明.md"

create_zip() {
  local src="$1" name="$2"
  if command -v zip >/dev/null 2>&1; then
    (cd "$OUT" && zip -qr "$name" "$src")
  elif command -v python3 >/dev/null 2>&1; then
    python3 - "$OUT" "$src" "$name" <<'PY'
import os
import sys
import zipfile

out, src, name = sys.argv[1], sys.argv[2], sys.argv[3]
root = os.path.join(out, src)
with zipfile.ZipFile(os.path.join(out, name), "w", zipfile.ZIP_DEFLATED) as zf:
    for base, _, files in os.walk(root):
        for f in sorted(files):
            full = os.path.join(base, f)
            zf.write(full, os.path.relpath(full, out))
PY
  else
    echo "未找到 zip 或 python3，跳过压缩包 $name 生成" >&2
  fi
}

create_zip "题目工程" "题目工程.zip"
create_zip "参考答案工程" "参考答案工程.zip"

echo "题目工程: $TASK"
echo "参考答案工程: $REF"
