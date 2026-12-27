#!/usr/bin/env bash
# Windows 11 / devkitPro MSYS2 build script for Def Jam: Fight for NY NX (Deko3D)
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export DEVKITPRO="${DEVKITPRO:-/opt/devkitpro}"
export PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:/usr/bin:$PATH"
BUILD="${BUILD_DIR:-$REPO/build-switch-dk}"
GEN="${DEFJAM_GEN_DIR:-$REPO/gen}"
JOBS="${JOBS:-6}"

LTO_ARGS=(-DDEFJAM_LTO=OFF)
if [ "${LTO:-0}" = "1" ]; then
    LTO_ARGS=(-DDEFJAM_LTO=ON -DDEFJAM_LTO_JOBS="${LTO_JOBS:-2}")
fi

echo "[build_switch_win] configuring in $BUILD (JOBS=$JOBS, LTO=${LTO:-0})..."
env -u CFLAGS -u CXXFLAGS -u LDFLAGS cmake -S "$REPO" -B "$BUILD" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/Switch.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_DEPENDS_USE_COMPILER=FALSE \
    -DDEFJAM_DEKO3D=ON \
    -DDEFJAM_VULKAN=OFF \
    -DDEFJAM_GEN_DIR="$GEN" \
    -DDEFJAM_SWITCH_ICON="$REPO/assets/icon_hd.jpg" \
    "${LTO_ARGS[@]}"

echo "[build_switch_win] compiling with -j$JOBS..."
env -u CFLAGS -u CXXFLAGS -u LDFLAGS make -C "$BUILD" -j"$JOBS"
echo "[build_switch_win] DONE: $BUILD/defjam_recomp.nro"
