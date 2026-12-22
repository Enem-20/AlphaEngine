#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

GCC="$ROOT/external/submodules/others/gcc"
BINUTILS="$ROOT/external/submodules/others/binutils"

NATIVE="$HOME/.cache/alphaengine/toolchains/v2/1915d8fe00e523080e0a060b8e89f614182df6ee5c8e79c0dd6f85ce88ed9f7a/install"

MINGW="$HOME/.cache/alphaengine/toolchains/v2/63e3e3a3925a5c587690bfceeb2294e810d233e31eab84ff977d5c18cac8026d/install"

PS1="$ROOT/build/tools/lto/linux-ps1/install"

PS1SDK="$ROOT/build/tools/ps1/PSn00bSDK-0.24-Linux"

WORK="$ROOT/build/tools/lto/windows-ps1"

PREFIX="$WORK/install"

HOST_DEPS="$WORK/host-dependencies/install"

RECIPE="$ROOT/cmake/toolchains/GCC/Recipes/Canadian/Build.cmake"

export WINEPREFIX="$HOME/.wine-alphaengine"
export WINEDEBUG=-all

test -f "$GCC/configure"
test -f "$BINUTILS/configure"
test -f "$RECIPE"

test -x "$NATIVE/bin/g++"
test -x "$MINGW/bin/x86_64-w64-mingw32-g++"
test -x "$PS1/bin/mipsel-none-elf-g++"

test -f "$PS1/runtime/lib/libstdc++.a"
test -f "$PS1/runtime/lib/libsupc++.a"

test -d "$PS1SDK/include/libpsn00b"

GCC_ID="$(git -C "$GCC" rev-parse HEAD)"
BINUTILS_ID="$(git -C "$BINUTILS" rev-parse HEAD)"

test "$(cat "$GCC/gcc/BASE-VER")" = "16.2.0"

for component in gmp mpfr mpc; do

    if [[ ! -f "$GCC/$component/configure" ]]; then

        echo "Missing dependency source: $GCC/$component"
        exit 1

    fi

done

mkdir -p "$WORK"

echo "===== Canadian Cross LTO ====="
echo "BUILD: x86_64-pc-linux-gnu"
echo "HOST: x86_64-w64-mingw32"
echo "TARGET: mipsel-none-elf"
echo "GCC: $GCC_ID"
echo "Binutils: $BINUTILS_ID"
echo "Prefix: $PREFIX"

cmake \
    -DALPHA_BUILD_TRIPLE=x86_64-pc-linux-gnu \
    -DALPHA_HOST_TRIPLE=x86_64-w64-mingw32 \
    -DALPHA_TARGET_TRIPLE=mipsel-none-elf \
    -DALPHA_GCC_VERSION=16.2.0 \
    -DALPHA_TARGET_ABI=mips1-o32-soft \
    -DALPHA_TARGET_THREADS=single \
    -DALPHA_CANADIAN_LTO=ON \
    -DALPHA_BUILD_JOBS=8 \
    -DALPHA_INSTALL_PREFIX="$PREFIX" \
    -DALPHA_WORK_ROOT="$WORK/build" \
    -DALPHA_BUILD_ROOT="$NATIVE" \
    -DALPHA_HOST_ROOT="$MINGW" \
    -DALPHA_TARGET_ROOT="$PS1" \
    -DALPHA_TARGET_TOOLS="$PS1" \
    -DALPHA_HOST_DEPS="$HOST_DEPS" \
    -DALPHA_GCC_SOURCE="$GCC" \
    -DALPHA_GCC_SOURCE_ID="$GCC_ID" \
    -DALPHA_BINUTILS_SOURCE="$BINUTILS" \
    -DALPHA_BINUTILS_SOURCE_ID="$BINUTILS_ID" \
    -DALPHA_GMP_SOURCE="$GCC/gmp" \
    -DALPHA_MPFR_SOURCE="$GCC/mpfr" \
    -DALPHA_MPC_SOURCE="$GCC/mpc" \
    -DALPHA_PS1_STDLIB="$PS1/runtime" \
    -DALPHA_PS1_SDK="$PS1SDK" \
    -P "$RECIPE"

echo "===== Canadian Cross build: PASS ====="
