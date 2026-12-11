#!/usr/bin/env bash
# release.sh - mdpad 一键打版
#
# 流程：工作区检查 → 版本号 patch +1（唯一来源 CMakeLists.txt 的
# project(VERSION)，代码/属性页/包名都从这里摊出去）→ 重新 configure →
# 构建 → 全量自检 → commit → tag v<版本> → CPack ZIP → 搬进 publish/。
#
# 失败即停：构建或自检不过就还原版本号退出，不产出包、不 commit。

set -euo pipefail
cd "$(dirname "$0")/.."
ROOT="$(pwd)"

step() { printf '\n== %s ==\n' "$*"; }

# --- 前置：工作区必须干净，exe 不能占用 -----------------------------------
step "前置检查"
if [ -n "$(git status --porcelain)" ]; then
  echo '!! 工作区不干净，先提交：'
  git status --short
  exit 1
fi
taskkill //IM mdpad.exe //F >/dev/null 2>&1 || true

# --- 版本号 +1 -------------------------------------------------------------
step "版本号"
VER=$(sed -n '/project(mdpad VERSION/s/.*VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[ -n "$VER" ] || { echo '!! CMakeLists.txt 里找不到 project(mdpad VERSION x.y.z)'; exit 1; }
MAJOR=${VER%.*}; MAJOR=${MAJOR%.*}
MINOR=${VER#*.}; MINOR=${MINOR%%.*}
PATCH=${VER##*.}
NEW="$MAJOR.$MINOR.$((PATCH + 1))"
echo "$VER -> $NEW"

restore() {
  git checkout -- CMakeLists.txt
  echo '!! 已还原版本号，未 commit、未打 tag'
}
# 用 EXIT 而不是 ERR：exit 1 这种显式退出不触发 ERR trap，版本号会留在半路
COMMITTED=0
trap 'if [ "$COMMITTED" = 0 ]; then restore; fi' EXIT

sed -i "s/project(mdpad VERSION $VER/project(mdpad VERSION $NEW/" CMakeLists.txt
grep -q "project(mdpad VERSION $NEW" CMakeLists.txt || { echo '!! 版本号替换未生效'; exit 1; }

# --- 重新 configure + 构建（CMakeLists 变了必须重新生成）-------------------
step "构建"
cmake -S . -B build
cmake --build build --config Release --target mdpad

# --- 全量自检 --------------------------------------------------------------
step "自检"
# GUI 程序：自检输出全在 stderr，必须 2>&1 合进来
./build/Release/mdpad.exe --selftest 2>&1 | tee /tmp/mdpad-selftest.log | grep -E "FAIL" && {
  echo '!! 自检有 FAIL'; exit 1;
}
grep -q "全部通过" /tmp/mdpad-selftest.log || { echo '!! 自检未全部通过'; exit 1; }
echo "自检通过：$(grep -c '\[ok\]' /tmp/mdpad-selftest.log) 条"

# --- commit + tag ----------------------------------------------------------
step "commit + tag"
git add CMakeLists.txt
git commit -m "release $NEW"
git tag -a "v$NEW" -m "mdpad $NEW"
COMMITTED=1
trap - EXIT   # 到这里版本号已提交，失败也不用还原

# --- 打包 ------------------------------------------------------------------
step "打包"
( cd build && cpack -C Release ) || ( cd build && cmake --build . --config Release --target package )
ZIP="build/mdpad-$NEW-win64.zip"
[ -f "$ZIP" ] || { echo "!! 没找到 $ZIP"; exit 1; }
mkdir -p publish
mv "$ZIP" publish/
ls -lh "publish/mdpad-$NEW-win64.zip"

# --- 产物验证 --------------------------------------------------------------
step "产物验证"
BUILT=$(./build/Release/mdpad.exe --version)
echo "$BUILT"
echo "$BUILT" | grep -q "$NEW" || { echo "!! --version 输出不含 $NEW"; exit 1; }
echo "完成：v$NEW 已 tag，包在 publish/mdpad-$NEW-win64.zip"
