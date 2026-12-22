#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

NATIVE="$HOME/.cache/alphaengine/toolchains/v2/1915d8fe00e523080e0a060b8e89f614182df6ee5c8e79c0dd6f85ce88ed9f7a/install"

MINGW="$HOME/.cache/alphaengine/toolchains/v2/63e3e3a3925a5c587690bfceeb2294e810d233e31eab84ff977d5c18cac8026d/install"

WORK="$ROOT/build/validation/canadian-desktop-lto"

export WINEPREFIX="$HOME/.wine-alphaengine"
export WINEDEBUG=-all

mkdir -p "$WORK"

cat > "$WORK/library.cpp" <<\CPP
extern "C" int calculate(int value)
{
    return value * 7 + 3;
}
CPP

cat > "$WORK/main.cpp" <<\CPP
#include <cstdio>

extern "C" int calculate(int);

int main()
{
    const int result = calculate(5);

    std::printf("AlphaEngine LTO: %d\n", result);

    return result == 38 ? 0 : 1;
}
CPP

run_tool()
{
    local host="$1"
    local tool="$2"

    shift 2

    if [[ "$host" == windows ]]; then

        wine "$WINDOWS/bin/$TRIPLE-$tool.exe" "$@"

    else

        local executable=""

        for candidate in \
            "$LINUX/bin/$TRIPLE-$tool" \
            "$LINUX/bin/$tool"
        do
            if [[ -x "$candidate" ]]; then
                executable="$candidate"
                break
            fi
        done

        if [[ -z "$executable" ]]; then

            case "$tool" in
                objdump|nm|size|readelf)
                    if [[ "$platform" != linux ]]; then
                        echo "Missing target tool: $tool"
                        return 1
                    fi

                    executable="$(command -v "$tool")" \
                        || return 1
                    ;;

                *)
                    echo "Missing compiler tool: $tool"
                    return 1
                    ;;
            esac

        fi

        "$executable" "$@"

    fi
}

run_case()
{
    local producer="$1"
    local consumer="$2"
    local mode="$3"

    local directory="$WORK/$platform-$producer-$consumer-$mode"

    mkdir -p "$directory" || return 1
    cd "$directory" || return 1

    cp "$WORK/library.cpp" . || return 1
    cp "$WORK/main.cpp" . || return 1

    rm -f \
        library.o \
        main.o \
        libprobe.a \
        probe.exe \
        probe.elf \
        link.log \
        symbols.txt \
        main.asm \
        runtime.txt \
        sections.txt \
        library.symbols.txt \
        || return 1

    local object_flag=-fno-fat-lto-objects

    if [[ "$mode" != SLIM ]]; then
        object_flag=-ffat-lto-objects
    fi

    local common_flags=(
        -std=c++26
        -O2
    )

    local library_flags=(
        "${common_flags[@]}"
        -flto
        -fuse-linker-plugin
        "$object_flag"
    )

    local consumer_flags=(
        "${library_flags[@]}"
    )

    if [[ "$mode" == FAT-NOLTO ]]; then

        consumer_flags=(
            "${common_flags[@]}"
            -fno-lto
            -fno-use-linker-plugin
        )

    fi

    echo "===== COMPILE LIBRARY ====="

    run_tool "$producer" g++ \
        "${library_flags[@]}" \
        -c library.cpp \
        -o library.o || return 1

    echo "===== VERIFY LTO IR ====="

    run_tool linux objdump \
        -h library.o > sections.txt || return 1

    grep -q "\.gnu\.lto_" sections.txt || {
        echo "ERROR: LTO IR missing"
        return 1
    }

    echo "LTO IR: PASS"

    echo "===== CREATE ARCHIVE ====="

    run_tool "$producer" gcc-ar \
        rcs libprobe.a library.o || return 1

    run_tool "$producer" gcc-ranlib \
        libprobe.a || return 1

    echo "===== COMPILE CONSUMER ====="

    run_tool "$consumer" g++ \
        "${consumer_flags[@]}" \
        -c main.cpp \
        -o main.o || return 1

    echo "===== LINK ====="

    run_tool "$consumer" g++ \
        "${consumer_flags[@]}" \
        -static-libgcc \
        -static-libstdc++ \
        -v \
        main.o libprobe.a \
        -o "$PROGRAM" > link.log 2>&1 || {
            cat link.log
            return 1
        }

    echo "===== VERIFY LTO INVOCATION ====="

    if [[ "$mode" == FAT-NOLTO ]]; then

        if grep -Eq "lto1([.]exe)?([[:space:]]|\")" link.log; then
            echo "ERROR: Unexpected LTO compiler invocation"
            return 1
        fi

        echo "LTO explicitly disabled: PASS"

    else

        if ! grep -Eq "lto1([.]exe)?([[:space:]]|\")" link.log; then
            echo "ERROR: LTO compiler invocation missing"
            cat link.log
            return 1
        fi

        echo "LTO compiler invocation: PASS"

    fi

    echo "===== SYMBOL TABLE ====="

    run_tool linux nm \
        --defined-only \
        "$PROGRAM" > symbols.txt || return 1

    grep -E "[[:space:]]calculate$" symbols.txt || true

    echo "===== MAIN DISASSEMBLY ====="

    run_tool linux objdump \
        -d \
        --disassemble=main \
        "$PROGRAM" > main.asm || return 1

    cat main.asm

    grep -Fq "<main>:" main.asm || {
        echo "ERROR: main disassembly missing"
        return 1
    }

    local function_pattern="[[:space:]][TtWw][[:space:]]+calculate([.][^[:space:]]*)?$"

    local call_pattern="[[:space:]](callq?|jmpq?)[[:space:]].*<calculate([.][^>]*)?>"

    if [[ "$mode" == FAT-NOLTO ]]; then

        if ! grep -Eq "$function_pattern" symbols.txt; then
            echo "ERROR: Machine-code calculate missing"
            return 1
        fi

        if ! grep -Eq "$call_pattern" main.asm; then
            echo "ERROR: Expected non-LTO function call missing"
            return 1
        fi

        echo "Fat archive machine-code fallback: PASS"

    else

        if grep -Eq "$function_pattern" symbols.txt; then
            echo "ERROR: calculate machine code was not eliminated"
            return 1
        fi

        if grep -Eq "$call_pattern" main.asm; then
            echo "ERROR: calculate is still called"
            return 1
        fi

        local register="%esi"

        if [[ "$platform" == windows ]]; then
            register="%edx"
        fi

        if ! grep -Eq "mov[a-z]*[[:space:]]+[$]0x26,[[:space:]]*$register" main.asm; then
            echo "ERROR: Expected constant 38 not detected"
            return 1
        fi

        echo "Cross-TU constant folding: PASS"
        echo "Function elimination: PASS"

    fi

    echo "===== EXECUTABLE SIZE ====="

    run_tool linux size "$PROGRAM" || return 1

    echo "===== RUNTIME ====="

    if [[ "$platform" == windows ]]; then

        wine "./$PROGRAM" > runtime.txt || return 1

    elif [[ "$consumer" == windows ]]; then

        local sysroot="$WINDOWS/$TRIPLE/sysroot"

        "$sysroot/lib64/ld-linux-x86-64.so.2" \
            --library-path \
            "$WINDOWS/$TRIPLE/lib:$sysroot/lib/x86_64-linux-gnu:$sysroot/usr/lib/x86_64-linux-gnu" \
            "./$PROGRAM" > runtime.txt || return 1

    else

        "./$PROGRAM" > runtime.txt || return 1

    fi

    tr -d "\r" < runtime.txt > runtime-normalized.txt \
        || return 1

    cat runtime-normalized.txt

    grep -Fxq \
        "AlphaEngine LTO: 38" \
        runtime-normalized.txt || {
            echo "ERROR: Unexpected runtime result"
            return 1
        }

    echo "Runtime: PASS"

    return 0
}

echo "target,producer,consumer,mode,status" \
    > "$WORK/results.csv"

for platform in windows linux; do

    if [[ "$platform" == windows ]]; then

        TRIPLE=x86_64-w64-mingw32
        LINUX="$MINGW"
        PROGRAM=probe.exe

    else

        TRIPLE=x86_64-pc-linux-gnu
        LINUX="$NATIVE"
        PROGRAM=probe.elf

    fi

    WINDOWS="$ROOT/build/tools/lto/windows-$platform/install"

    test -f "$WINDOWS/bin/$TRIPLE-g++.exe"

    for producer in linux windows; do
        for consumer in linux windows; do
            for mode in SLIM FAT FAT-NOLTO; do

                name="$platform-$producer-$consumer-$mode"

                echo
                echo "===== $name ====="

                if (
                    run_case "$producer" "$consumer" "$mode"
                ) > "$WORK/$name.log" 2>&1
                then

                    echo "$platform,$producer,$consumer,$mode,PASS" \
                        >> "$WORK/results.csv"

                    echo "PASS"

                else

                    echo "$platform,$producer,$consumer,$mode,FAIL" \
                        >> "$WORK/results.csv"

                    tail -n 80 "$WORK/$name.log"

                fi

            done
        done
    done
done

echo
echo "===== FINAL RESULTS ====="

cat "$WORK/results.csv"

passed="$(grep -c ",PASS$" "$WORK/results.csv" || true)"
failed="$(grep -c ",FAIL$" "$WORK/results.csv" || true)"

echo
echo "PASSED: $passed"
echo "FAILED: $failed"

if [[ "$failed" != 0 || "$passed" != 24 ]]; then
    exit 1
fi

echo "===== DESKTOP LTO MATRIX: PASS ====="
