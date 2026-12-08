#!/usr/bin/env bash
#
# 下载并解压 C 核心构建所需的第三方依赖到仓库根目录的 native_deps/。
#
# 依赖内容：MediaInfo 26.10（头文件 + 运行时库）、FFmpeg 精简构建。
# ED2K 依赖的 rhash 由 vcpkg 提供，不在此包内。
#
# 用法：
#   bash scripts/fetch_native_deps.sh
#
# 可通过环境变量覆盖版本：
#   CINEDECK_NATIVE_DEPS_TAG=native-deps-v1 bash scripts/fetch_native_deps.sh

set -euo pipefail

REPO="huanglian666/CineDeck"
TAG="${CINEDECK_NATIVE_DEPS_TAG:-native-deps-v1}"
# Release tag 形如 native-deps-v1，对应附件名为 native_deps-v1.tar.gz
ASSET="${CINEDECK_NATIVE_DEPS_ASSET:-native_deps-${TAG#native-deps-}.tar.gz}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEST="$ROOT/native_deps"
ARCHIVE="$ROOT/.${ASSET}"
URL="https://github.com/${REPO}/releases/download/${TAG}/${ASSET}"

# 已存在关键依赖时直接跳过，避免重复下载
if [[ -f "$DEST/aarch64-apple-darwin/mediainfo/MediaInfoLib/libmediainfo.0.dylib" ]] ||
   [[ -f "$DEST/x86_64-pc-windows-msvc/mediainfo/MediaInfo_DLL_26.10_Windows_x64_WithoutInstaller/MediaInfo.dll" ]]; then
    echo "native_deps 已存在，跳过下载。"
    exit 0
fi

echo "下载依赖包: $URL"
curl -fL --retry 3 --retry-delay 2 "$URL" -o "$ARCHIVE"

echo "解压到: $ROOT"
tar -xzf "$ARCHIVE" -C "$ROOT"
rm -f "$ARCHIVE"

echo "native_deps 已就绪。"
