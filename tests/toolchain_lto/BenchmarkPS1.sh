#!/usr/bin/env bash

set -Eeuo pipefail

trap "echo ERROR: benchmark failed" ERR

ROOT="$(git rev-parse --show-toplevel)"

cd "$ROOT"

PREFIX="$ROOT/build/tools/lto/linux-ps1/install"
TARGET=mipsel-none-elf
VERSION=16.2.0
JOBS=8

CXX="$PREFIX/bin/$TARGET-g++"
CC="$PREFIX/bin/$TARGET-gcc"
AR="$PREFIX/bin/$TARGET-gcc-ar"
RANLIB="$PREFIX/bin/$TARGET-gcc-ranlib"
NM="$PREFIX/bin/$TARGET-gcc-nm"
SIZE="$PREFIX/bin/$TARGET-size"

PLUGIN="$PREFIX/libexec/gcc/$TARGET/$VERSION/liblto_plugin.so"

WORK="$ROOT/build/validation/ps1-lto-benchmark"

mkdir -p "$WORK"

echo "===== TOOLCHAIN PREFLIGHT ====="

for tool in "$CXX" "$CC" "$AR" "$RANLIB" "$NM" "$SIZE"; do
    if [ ! -x "$tool" ]; then
        echo "Missing executable: $tool"
        exit 1
    fi
done

test -f "$PLUGIN"
test -x "$("$CXX" -print-prog-name=lto1)"

test -f "$PREFIX/runtime/lib/libstdc++.a"
test -f "$PREFIX/runtime/lib/libsupc++.a"

"$CXX" -dumpfullversion
"$CXX" -dumpmachine

echo "===== MINIMAL LTO PREFLIGHT ====="

mkdir -p "$WORK/probe"

printf "%s\n" \
    "extern \"C\" int calculate(int x) { return x * 7 + 3; }" \
    > "$WORK/probe/library.cpp"

printf "%s\n" \
    "extern \"C\" int calculate(int);" \
    "volatile int result;" \
    "extern \"C\" void _start() { result = calculate(5); for (;;) {} }" \
    > "$WORK/probe/main.cpp"

FLAGS=(
    -O2
    -flto
    -fno-fat-lto-objects
    -ffreestanding
    -fno-exceptions
    -fno-rtti
    -fno-pic
    -march=r3000
    -mabi=32
    -msoft-float
    -mno-abicalls
    -G0
)

"$CXX" "${FLAGS[@]}" \
    -c "$WORK/probe/library.cpp" \
    -o "$WORK/probe/library.o"

rm -f "$WORK/probe/libprobe.a"

"$AR" rcs "$WORK/probe/libprobe.a" \
    "$WORK/probe/library.o"

"$RANLIB" "$WORK/probe/libprobe.a"

"$CXX" "${FLAGS[@]}" \
    -fuse-linker-plugin \
    -nostdlib \
    -Wl,-Ttext=0x80010000 \
    -Wl,-e,_start \
    "$WORK/probe/main.cpp" \
    "$WORK/probe/libprobe.a" \
    -o "$WORK/probe/probe.elf"

echo "===== MINIMAL LTO: PASS ====="

RESULTS="$WORK/results.csv"

echo "profile,text,data,bss,total,elf_bytes,build_seconds" \
    > "$RESULTS"

for optimization in O2 O3 Os; do

    for mode in no-lto lto; do

        NAME="$optimization-$mode"
        BUILD="$WORK/$NAME"

        echo
        echo "===== BUILD $NAME ====="

        OPT_FLAGS="-$optimization -DNDEBUG"

        if [ "$mode" = lto ]; then
            IPO=ON
        else
            IPO=OFF
        fi

        START="$(date +%s)"

        cmake --preset ps1 \
            -B "$BUILD" \
            --fresh \
            -DCMAKE_BUILD_TYPE=Release \
            -DALPHA_USE_PREBUILT_TOOLCHAINS=OFF \
            -DALPHA_BUILD_PS1_GCC=OFF \
            -DALPHA_PS1_GXX="$CXX" \
            -DALPHA_PS1_STDLIB="$PREFIX/runtime" \
            -DCMAKE_C_FLAGS_RELEASE="$OPT_FLAGS" \
            -DCMAKE_CXX_FLAGS_RELEASE="$OPT_FLAGS" \
            -DCMAKE_C_COMPILER_AR="$AR" \
            -DCMAKE_CXX_COMPILER_AR="$AR" \
            -DCMAKE_C_COMPILER_RANLIB="$RANLIB" \
            -DCMAKE_CXX_COMPILER_RANLIB="$RANLIB" \
            -DCMAKE_INTERPROCEDURAL_OPTIMIZATION="$IPO" \
            -DCMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE="$IPO" \
            -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

        echo "===== VERIFY COMPILER ====="

        grep -E \
            "^(CMAKE_CXX_COMPILER|ALPHA_PS1_GXX|ALPHA_PS1_STDLIB|CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE):" \
            "$BUILD/CMakeCache.txt"

        if ! grep -Fq "$CXX" "$BUILD/compile_commands.json"; then
            echo "ERROR: unexpected compiler"
            exit 1
        fi

        if [ "$mode" = lto ]; then
            if ! grep -q -- "-flto" "$BUILD/compile_commands.json"; then
                echo "ERROR: CMake did not enable LTO"
                exit 1
            fi
        fi

        cmake --build "$BUILD" --parallel "$JOBS"

        END="$(date +%s)"
        ELAPSED="$((END - START))"

        ELF="$(find "$BUILD/bin" \
            -maxdepth 1 \
            -type f \
            -name "*.elf" \
            -print -quit)"

        if [ -z "$ELF" ]; then
            echo "ERROR: PS1 ELF not found"
            exit 1
        fi

        "$SIZE" "$ELF"

        "$NM" -u "$ELF" > "$BUILD/undefined.txt"

        if [ -s "$BUILD/undefined.txt" ]; then
            cat "$BUILD/undefined.txt"
            exit 1
        fi

        read -r TEXT DATA BSS TOTAL REST \
            < <("$SIZE" "$ELF" | tail -n 1)

        FILE_SIZE="$(stat -c %s "$ELF")"

        echo "$NAME,$TEXT,$DATA,$BSS,$TOTAL,$FILE_SIZE,$ELAPSED" \
            >> "$RESULTS"

        echo "===== PASS: $NAME ====="

    done

done

echo
echo "===== BENCHMARK RESULTS ====="

cat "$RESULTS"

echo
echo "===== ALL BUILDS PASSED ====="
