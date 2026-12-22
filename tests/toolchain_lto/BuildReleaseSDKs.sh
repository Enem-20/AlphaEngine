#!/usr/bin/env bash

set -Eeuo pipefail

trap "echo ERROR: line \$LINENO, exit code \$?" ERR

ROOT="$(git rev-parse --show-toplevel)"

WORK="$ROOT/build/release-sdk"
PACKAGES="$ROOT/build/packages/v2-lto"

CACHE="$(cat "$ROOT/build/validation/release-resolver.path")"

PS1SDK="$ROOT/build/tools/ps1/PSn00bSDK-0.24-Linux"

export LC_ALL=C

mkdir -p "$WORK"

test -d "$CACHE"
test -s "$PACKAGES/Toolchains.v2.lock.json"
test -d "$PS1SDK"

for target in linux-x86_64 windows-x86_64 ps1-mipsel; do

    echo
    echo "===== BUILD SDK: $target ====="

    PREFIX="$(cat "$CACHE/$target.path")"

    BUILD="$WORK/$target/build"
    INSTALL="$WORK/$target/install"

    test -s "$PREFIX/manifest.json"

    case "$target" in
        linux-x86_64)
            TRIPLE=x86_64-pc-linux-gnu
            ;;
        windows-x86_64)
            TRIPLE=x86_64-w64-mingw32
            ;;
        ps1-mipsel)
            TRIPLE=mipsel-none-elf
            ;;
    esac

    CC="$PREFIX/bin/$TRIPLE-gcc"
    CXX="$PREFIX/bin/$TRIPLE-g++"

    test -x "$CC"
    test -x "$CXX"

    test "$("$CXX" -dumpfullversion)" = "16.2.0"
    test "$("$CXX" -dumpmachine)" = "$TRIPLE"

    echo "Compiler: $CXX"

    cmake -P "$ROOT/cmake/toolchains/Release.cmake" -- verify \
        "$PREFIX" --require-lto

    args=(
        -S "$ROOT"
        -B "$BUILD"
        -G Ninja
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_INSTALL_PREFIX=$INSTALL"
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
        "-DCMAKE_C_COMPILER=$CC"
        "-DCMAKE_CXX_COMPILER=$CXX"
        "-DALPHA_SDK_TARGET_ID=$target"
        -DALPHA_BUILD_EXAMPLE=OFF
        -DBUILD_TESTING=OFF
        -DALPHA_OPTIMIZATION=AUTO
        -DALPHA_LTO=ON
        -DALPHA_LTO_OBJECTS=FAT
        -DALPHA_USE_PREBUILT_TOOLCHAINS=ON
        "-DALPHA_TOOLCHAIN_V2_CACHE=$CACHE"
        "-DALPHA_TOOLCHAIN_V2_PACKAGES=$PACKAGES"
        "-DALPHA_TOOLCHAIN_V2_LOCK=$PACKAGES/Toolchains.v2.lock.json"
        -DALPHA_TOOLCHAIN_V2_OFFLINE=ON
    )

    if [[ "$target" == ps1-mipsel ]]; then

        args+=(
            -DALPHA_PLATFORM=PS1
            -DALPHA_PS1_CXX26=ON
            -DALPHA_BUILD_PS1_GCC=OFF
            -DALPHA_FETCH_PS1_SDK=OFF
            "-DALPHA_PS1_GXX=$CXX"
            "-DALPHA_PS1_STDLIB=$PREFIX/runtime"
            "-DALPHA_PS1_SDK=$PS1SDK"
            -DALPHA_PS1_PRIMITIVES=512
        )

    else

        args+=(
            -DALPHA_PROFILE=Release
            -DALPHA_BUNDLE_RUNTIME=ON
            -DALPHA_LUA_HINTS=OFF
        )

        if [[ "$target" == windows-x86_64 ]]; then

            args+=(
                -DCMAKE_SYSTEM_NAME=Windows
                -DCMAKE_SYSTEM_PROCESSOR=x86_64
                "-DCMAKE_RC_COMPILER=$PREFIX/bin/$TRIPLE-windres"
                "-DCMAKE_FIND_ROOT_PATH=$PREFIX/$TRIPLE"
                -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER
                -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY
                -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY
                -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY
            )

        fi

    fi

    echo "===== CONFIGURE ====="

    cmake "${args[@]}"

    echo "===== BUILD ====="

    cmake --build "$BUILD" --parallel 8

    echo "===== INSTALL ====="

    cmake --install "$BUILD"

    echo "===== SDK MANIFEST ====="

    CONFIG="$INSTALL/lib/cmake/AlphaEngine"

    test -s "$CONFIG/AlphaEngineConfig.cmake"
    test -s "$CONFIG/SDKManifest.json"
    test -s "$CONFIG/Optimization.cmake"
    test -s "$CONFIG/toolchains/GCC/Capabilities.cmake"

    cat "$CONFIG/SDKManifest.json"

    echo
    echo "===== SDK LIBRARIES ====="

    find "$INSTALL" -type f \
        \( -name "*.a" \
        -o -name "*.so" \
        -o -name "*.dll" \
        -o -name "*.lib" \) \
        -printf "%s %p\n" | sort -nr

    echo
    echo "===== SDK SIZE ====="

    du -sh "$INSTALL"

    echo "===== SDK $target: PASS ====="

done

echo
echo "===== ALL THREE RELEASE SDKS: PASS ====="
