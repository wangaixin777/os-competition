#!/usr/bin/env bash
# 生成竞赛提交用的两个完整工程目录：
#   release/题目工程/      基于 main-baseline 的起始工程
#   release/参考答案工程/  当前分支的参考实现
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../../.." && pwd)"
OUT="${1:-$ROOT/release}"
TASK="$OUT/题目工程"
REF="$OUT/参考答案工程"

rm -rf "$TASK" "$REF"
mkdir -p "$TASK" "$REF"

# 题目工程：原生 Lab3 基线 + 原课程指导书
git -C "$ROOT" archive main-baseline \
  Makefile README README.md kernel xv6-user linker \
  "lab3-实验指导书-v2.md" "lab3实验指导书" "实验指导-v1.md" \
  | tar -x -C "$TASK"

# 参考答案工程：当前分支源码 + 设计文档（排除大日志与本地资料）
tar -C "$ROOT" -cf - \
  Makefile README.md kernel xv6-user linker \
  docs/design \
  "docs/release/实验环境与构建配置说明.md" \
  "docs/release/实验复现操作指南.md" \
  "docs/release/工程整理与交付说明.md" \
  | tar -x -C "$REF"

# 环境辅助文件
cp "$ROOT/docs/release/环境依赖检查.sh" "$TASK/check_env.sh"
cp "$ROOT/docs/release/环境依赖检查.sh" "$REF/check_env.sh"
chmod +x "$TASK/check_env.sh" "$REF/check_env.sh"
cp "$ROOT/docs/release/实验环境与构建配置说明.md" "$TASK/环境与构建说明.md"
cp "$ROOT/docs/release/实验环境与构建配置说明.md" "$REF/环境与构建说明.md"

if command -v zip >/dev/null 2>&1; then
  (cd "$OUT" && zip -qr "题目工程.zip" "题目工程" && zip -qr "参考答案工程.zip" "参考答案工程")
  echo "已生成 zip 压缩包。"
fi

echo "题目工程: $TASK"
echo "参考答案工程: $REF"
