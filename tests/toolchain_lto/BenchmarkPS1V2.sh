#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"
cd "$ROOT"

PREFIX="$ROOT/build/tools/lto/linux-ps1/install"
TARGET=mipsel-none-elf

WORK="$ROOT/build/validation/ps1-lto-benchmark-v2"

CXX="$PREFIX/bin/$TARGET-g++"
AR="$PREFIX/bin/$TARGET-gcc-ar"
RANLIB="$PREFIX/bin/$TARGET-gcc-ranlib"
SIZE="$PREFIX/bin/$TARGET-size"
NM="$PREFIX/bin/$TARGET-nm"

mkdir -p "$WORK"

RESULTS="$WORK/results.csv"

echo "profile,text,data,bss,total,elf_bytes,exe_bytes,build_seconds" > "$RESULTS"

for profile in BALANCED SPEED SIZE; do

    case "$profile" in
        BALANCED) EXPECTED=-O2 ;;
        SPEED) EXPECTED=-O3 ;;
        SIZE) EXPECTED=-Os ;;
    esac

    for mode in OFF ON; do

        NAME="$profile-$mode"
        BUILD="$WORK/$NAME"

        echo
        echo "===== $NAME ====="

        cmake --preset ps1 \
            -B "$BUILD" \
            --fresh \
            -DCMAKE_BUILD_TYPE=Release \
            -DALPHA_BUILD_PS1_GCC=OFF \
            -DALPHA_PS1_GXX="$CXX" \
            -DALPHA_PS1_STDLIB="$PREFIX/runtime" \
            -DALPHA_OPTIMIZATION="$profile" \
            -DALPHA_LTO="$mode" \
            -DCMAKE_C_COMPILER_AR="$AR" \
            -DCMAKE_CXX_COMPILER_AR="$AR" \
            -DCMAKE_C_COMPILER_RANLIB="$RANLIB" \
            -DCMAKE_CXX_COMPILER_RANLIB="$RANLIB" \
            -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$ROOT/tests/toolchain_lto/OptimizationExperiment.cmake" \
            -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

        cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- --build "$BUILD" --optimization "$EXPECTED" --lto "$mode"

        START="$(date +%s)"

        cmake --build "$BUILD" --parallel 8

        END="$(date +%s)"

        ELF="$BUILD/bin/AlphaPS1.elf"
        EXE="$BUILD/bin/AlphaPS1.exe"

        test -f "$ELF"
        test -f "$EXE"

        "$NM" -u "$ELF" > "$BUILD/undefined.txt"

        test ! -s "$BUILD/undefined.txt"

        read -r TEXT DATA BSS TOTAL REST \
            < <("$SIZE" "$ELF" | tail -n 1)

        ELF_BYTES="$(stat -c %s "$ELF")"
        EXE_BYTES="$(stat -c %s "$EXE")"

        echo "$NAME,$TEXT,$DATA,$BSS,$TOTAL,$ELF_BYTES,$EXE_BYTES,$((END - START))" \
            >> "$RESULTS"

        ctest --test-dir "$BUILD" --output-on-failure

        echo "===== PASS: $NAME ====="

    done
done

echo
echo "===== RESULTS ====="

cat "$RESULTS"

echo "===== ALL BENCHMARKS PASSED ====="
