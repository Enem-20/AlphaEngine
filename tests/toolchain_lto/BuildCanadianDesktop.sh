#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

GCC="$ROOT/external/submodules/others/gcc"
BINUTILS="$ROOT/external/submodules/others/binutils"

NATIVE="$HOME/.cache/alphaengine/toolchains/v2/1915d8fe00e523080e0a060b8e89f614182df6ee5c8e79c0dd6f85ce88ed9f7a/install"

MINGW="$HOME/.cache/alphaengine/toolchains/v2/63e3e3a3925a5c587690bfceeb2294e810d233e31eab84ff977d5c18cac8026d/install"

DEPS="$ROOT/build/tools/lto/windows-ps1/host-dependencies/install"

OLD="$HOME/.local/share/alphaengine/toolchains"

RECIPE="$ROOT/cmake/toolchains/GCC/Recipes/Canadian/Build.cmake"

export WINEPREFIX="$HOME/.wine-alphaengine"
export WINEDEBUG=-all

GCC_ID="$(git -C "$GCC" rev-parse HEAD)"
BINUTILS_ID="$(git -C "$BINUTILS" rev-parse HEAD)"

test "$(cat "$GCC/gcc/BASE-VER")" = "16.2.0"

for lib in gmp mpfr mpc zstd; do
    test -f "$DEPS/lib/lib$lib.a"
done

test -f "$DEPS/include/zstd.h"

build_target()
{
    local platform="$1"
    local target
    local abi
    local threads
    local source_root
    local target_tools

    local extra_args=()

    case "$platform" in

        windows)

            target=x86_64-w64-mingw32
            abi=x86_64-ucrt
            threads=win32

            source_root="$MINGW"
            target_tools="$MINGW"

            ;;

        linux)

            target=x86_64-pc-linux-gnu
            abi=x86_64-glibc
            threads=posix

            source_root="$NATIVE"

            local old_linux
            old_linux="$(cat "$OLD/windows-linux-162-path.txt")"

            local sysroot
            sysroot="$old_linux/$target/sysroot"

            test -f "$sysroot/usr/include/features.h"

            extra_args+=(
                "-DALPHA_TARGET_SYSROOT=$sysroot"
            )

            target_tools="$ROOT/build/tools/lto/linux-desktop-tools"

            mkdir -p "$target_tools/bin"
            mkdir -p "$target_tools/$target/bin"

            for tool in ar as ld nm ranlib objdump readelf; do

                local executable=""

                for candidate in \
                    "$NATIVE/bin/$target-$tool" \
                    "$NATIVE/$target/bin/$tool" \
                    "$NATIVE/bin/$tool"
                do
                    if [[ -x "$candidate" ]]; then
                        executable="$candidate"
                        break
                    fi
                done

                if [[ -z "$executable" ]]; then
                    executable="$(command -v "$tool")"
                fi

                test -x "$executable"

                ln -sfn "$executable" \
                    "$target_tools/bin/$target-$tool"

                ln -sfn "$executable" \
                    "$target_tools/$target/bin/$tool"

            done

            "$target_tools/$target/bin/ld" --version

            "$target_tools/$target/bin/ld" --help \
                > "$target_tools/ld-help.txt"

            grep -q -- "-plugin" "$target_tools/ld-help.txt"

            ;;

        *)
            echo "Unknown target: $platform"
            return 1
            ;;
    esac

    local work="$ROOT/build/tools/lto/windows-$platform"
    local prefix="$work/install"

    mkdir -p "$work"

    echo
    echo "========================================"
    echo "BUILD: x86_64-pc-linux-gnu"
    echo "HOST: x86_64-w64-mingw32"
    echo "TARGET: $target"
    echo "THREADS: $threads"
    echo "PREFIX: $prefix"
    echo "========================================"

    cmake \
        -DALPHA_BUILD_TRIPLE=x86_64-pc-linux-gnu \
        -DALPHA_HOST_TRIPLE=x86_64-w64-mingw32 \
        "-DALPHA_TARGET_TRIPLE=$target" \
        -DALPHA_GCC_VERSION=16.2.0 \
        "-DALPHA_TARGET_ABI=$abi" \
        "-DALPHA_TARGET_THREADS=$threads" \
        -DALPHA_CANADIAN_LTO=ON \
        -DALPHA_BUILD_JOBS=8 \
        "-DALPHA_INSTALL_PREFIX=$prefix" \
        "-DALPHA_WORK_ROOT=$work/build" \
        "-DALPHA_BUILD_ROOT=$NATIVE" \
        "-DALPHA_HOST_ROOT=$MINGW" \
        "-DALPHA_TARGET_ROOT=$source_root" \
        "-DALPHA_TARGET_TOOLS=$target_tools" \
        "-DALPHA_HOST_DEPS=$DEPS" \
        "-DALPHA_GCC_SOURCE=$GCC" \
        "-DALPHA_GCC_SOURCE_ID=$GCC_ID" \
        "-DALPHA_BINUTILS_SOURCE=$BINUTILS" \
        "-DALPHA_BINUTILS_SOURCE_ID=$BINUTILS_ID" \
        "-DALPHA_GMP_SOURCE=$GCC/gmp" \
        "-DALPHA_MPFR_SOURCE=$GCC/mpfr" \
        "-DALPHA_MPC_SOURCE=$GCC/mpc" \
        "${extra_args[@]}" \
        -P "$RECIPE"

    echo
    echo "===== COMPILER VERSION ====="

    wine "$prefix/bin/$target-g++.exe" -v

    echo
    echo "===== Windows -> $platform: PASS ====="
}

case "${1:-all}" in
    windows)
        build_target windows
        ;;
    linux)
        build_target linux
        ;;
    all)
        build_target windows
        build_target linux
        ;;
    *)
        echo "Usage: $0 [windows|linux|all]"
        exit 1
        ;;
esac
