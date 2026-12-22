#!/usr/bin/env bash

set -Eeuo pipefail

trap "echo ERROR: line \$LINENO, exit code \$?" ERR

cd /workspace

ROOT="$PWD"
WORK="$ROOT/build/debug-sdk-portable"
PACKAGES="$WORK/packages"
BUILD="$WORK/linux-x86_64/build"
INSTALL="$WORK/linux-x86_64/install"

LOCK=/host-source/build/packages/v2-lto/Toolchains.v2.lock.json
read -r NAME expected < <(cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- package "$LOCK")
PREFIX="$WORK/toolchain/$expected/install"

export LC_ALL=C
export HOME="$WORK/home"
export XDG_CACHE_HOME="$HOME/.cache"

mkdir -p "$HOME" "$XDG_CACHE_HOME"

echo "HOME: $HOME"
echo "XDG_CACHE_HOME: $XDG_CACHE_HOME"

echo "===== PORTABLE SDK BUILD STARTED ====="

echo "===== HOST ABI ====="

getconf GNU_LIBC_VERSION

test "$(getconf GNU_LIBC_VERSION)" = "glibc 2.35"

mkdir -p "$PACKAGES"

echo "===== IMPORT RELEASE COMPILER ====="

cp -a \
    "/host-source/build/packages/v2-lto/$NAME" \
    "$PACKAGES/$NAME"

printf "%s  %s\n" "$expected" "$PACKAGES/$NAME" |
    sha256sum -c -

mkdir -p "$WORK/toolchain/$expected"

if [[ ! -s "$PREFIX/manifest.json" ]]; then

    tar -xzf "$PACKAGES/$NAME" \
        -C "$WORK/toolchain/$expected"

fi

cmake -P cmake/toolchains/Release.cmake -- verify \
    "$PREFIX" --require-lto

CC="$PREFIX/bin/x86_64-pc-linux-gnu-gcc"
CXX="$PREFIX/bin/x86_64-pc-linux-gnu-g++"

test -x "$CC"
test -x "$CXX"

"$CXX" -v

echo "===== CONFIGURE PORTABLE SDK ====="

cmake --fresh \
    -S "$ROOT" \
    -B "$BUILD" \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    "-DCMAKE_INSTALL_PREFIX=$INSTALL" \
    "-DCMAKE_C_COMPILER=$CC" \
    "-DCMAKE_CXX_COMPILER=$CXX" \
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
    -DALPHA_USE_MANAGED_NATIVE_GCC=OFF \
    -DALPHA_USE_PREBUILT_TOOLCHAINS=OFF \
    "-DALPHA_TOOLCHAIN_V2_CACHE=$WORK/cache" \
    -DALPHA_TOOLCHAIN_V2_OFFLINE=ON \
    -DALPHA_SDK_TARGET_ID=linux-x86_64 \
    -DALPHA_PROFILE=Development \
    -DALPHA_BUILD_EXAMPLE=OFF \
    -DALPHA_BUNDLE_RUNTIME=ON \
    -DALPHA_LUA_HINTS=OFF \
    -DALPHA_OPTIMIZATION=AUTO \
    -DALPHA_LTO=OFF \
    -DALPHA_LTO_OBJECTS=FAT \
    -DBUILD_TESTING=OFF

echo "===== BUILD PORTABLE SDK ====="

cmake --build "$BUILD" --parallel 8

echo "===== INSTALL PORTABLE SDK ====="

cmake --install "$BUILD"

echo "===== GLIBC ABI VALIDATION ====="

cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- abi "$INSTALL"

echo "===== SDK MANIFEST ====="

cat "$INSTALL/lib/cmake/AlphaEngine/SDKManifest.json"

echo "===== SDK SIZE ====="

du -sh "$INSTALL"

echo "===== PORTABLE LINUX SDK: PASS ====="
