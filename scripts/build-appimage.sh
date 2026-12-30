#!/usr/bin/env bash
set -euo pipefail

VERSION="1.0"
ARCH="x86_64"
OUT="RMP-v${VERSION}-${ARCH}.AppImage"
RUNTIME_CACHE=".cache-appimage/runtime-${ARCH}"

cd "$(dirname "$0")/.."

echo "[1/4] Building RMP binary and AppDir..."
make clean >/dev/null
make appdir

echo "[2/4] Preparing AppImage Type 2 runtime..."
if command -v appimagetool >/dev/null 2>&1; then
    echo "Using system appimagetool..."
    ARCH="${ARCH}" appimagetool --no-appstream AppDir "${OUT}"
    chmod +x "${OUT}"
    ls -lh "${OUT}"
    exit 0
fi

if ! command -v mksquashfs >/dev/null 2>&1; then
    echo "ERROR: Neither appimagetool nor mksquashfs found."
    echo "  Ubuntu/Mint: sudo apt install squashfs-tools"
    echo "  Arch:        sudo pacman -S squashfs-tools"
    exit 1
fi

mkdir -p .cache-appimage
if [ ! -f "${RUNTIME_CACHE}" ]; then
    echo "Downloading official AppImage Type 2 runtime (${ARCH})..."
    curl -fsSL \
        "https://github.com/AppImage/type2-runtime/releases/latest/download/runtime-${ARCH}" \
        -o "${RUNTIME_CACHE}"
fi

echo "[3/4] Packing SquashFS image..."
TMP_SQFS=".cache-appimage/rmp.squashfs"
rm -f "${TMP_SQFS}" "${OUT}"
mksquashfs AppDir "${TMP_SQFS}" -root-owned -noappend -comp zstd -Xcompression-level 19 >/dev/null

echo "[4/4] Assembling ${OUT}..."
cat "${RUNTIME_CACHE}" "${TMP_SQFS}" > "${OUT}"
chmod +x "${OUT}"
rm -f "${TMP_SQFS}"

ls -lh "${OUT}"
echo "Built ${OUT} successfully!"
