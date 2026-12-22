#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

cd "$ROOT"
WORK="$ROOT/build/tools/lto/release/linux-ps1"
PREFIX="$WORK/install"

test "$(getconf GNU_LIBC_VERSION)" = "glibc 2.35"

# Use the same pinned sources and freestanding STL as the PS1 preset.
cmake \
    "-DALPHA_INSTALL_PREFIX=$PREFIX" \
    "-DALPHA_WORK_ROOT=$WORK/build" \
    -DALPHA_PS1_GCC_JOBS=8 \
    -P "$ROOT/cmake/scripts/BuildPlayStationGCC.cmake"

echo
echo "===== COMPILER VERSION ====="

"$PREFIX/bin/mipsel-none-elf-g++" -v

echo
echo "===== PORTABLE TREE ====="

cmake -P "$ROOT/cmake/toolchains/Release.cmake" -- check "$PREFIX"

echo
echo "===== HOST GLIBC REQUIREMENTS ====="

cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- abi "$PREFIX" host

echo
echo "===== RELEASE PS1 BUILD: PASS ====="
