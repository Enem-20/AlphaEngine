#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

LINUX="${ALPHA_TEST_LINUX_PS1_ROOT:-$ROOT/build/tools/lto/linux-ps1/install}"
WINDOWS="$ROOT/build/tools/lto/windows-ps1/install"

WORK="$ROOT/build/validation/canadian-ps1-lto"

TRIPLE=mipsel-none-elf

export WINEPREFIX="$HOME/.wine-alphaengine"
export WINEDEBUG=-all

mkdir -p "$WORK"

cd "$WORK"

cat > library.cpp <<\CPP
extern "C" int calculate(int value)
{
    return value * 7 + 3;
}
CPP

cat > main.cpp <<\CPP
extern "C" int calculate(int);

volatile int result;

extern "C" void _start()
{
    result = calculate(5);

    for (;;) {
        asm volatile("" ::: "memory");
    }
}
CPP

FLAGS=(
    -O2
    -march=r3000
    -mtune=r3000
    -mabi=32
    -msoft-float
    -mno-abicalls
    -mno-llsc
    -G0
    -ffreestanding
    -fno-pic
    -fno-exceptions
    -fno-rtti
    -fno-stack-protector
)

run_tool()
{
    local host="$1"
    local tool="$2"

    shift 2

    if [[ "$host" == linux ]]; then
        "$LINUX/bin/$TRIPLE-$tool" "$@"
    else
        wine "$WINDOWS/bin/$TRIPLE-$tool.exe" "$@"
    fi
}

run_case()
{
    local producer="$1"
    local consumer="$2"
    local objects="$3"

    local directory="$WORK/$producer-$consumer-$objects"

    mkdir -p "$directory"

    cd "$directory"

    cp "$WORK/library.cpp" .
    cp "$WORK/main.cpp" .

    rm -f library.o main.o libprobe.a probe.elf

    local object_flag=-fno-fat-lto-objects

    if [[ "$objects" == FAT ]]; then
        object_flag=-ffat-lto-objects
    fi

    echo "===== COMPILE LIBRARY ====="

    run_tool "$producer" g++ \
        "${FLAGS[@]}" \
        -flto \
        -fuse-linker-plugin \
        "$object_flag" \
        -c library.cpp \
        -o library.o || return 1

    echo "===== VERIFY LTO SECTIONS ====="

    "$LINUX/bin/$TRIPLE-objdump" \
        -h library.o > sections.txt || return 1

    grep -q "\.gnu\.lto_" sections.txt || return 1

    echo "===== CREATE ARCHIVE ====="

    run_tool "$producer" gcc-ar \
        rcs libprobe.a library.o || return 1

    run_tool "$producer" gcc-ranlib \
        libprobe.a || return 1

    echo "===== COMPILE CONSUMER ====="

    run_tool "$consumer" g++ \
        "${FLAGS[@]}" \
        -flto \
        -fuse-linker-plugin \
        "$object_flag" \
        -c main.cpp \
        -o main.o || return 1

    echo "===== LINK ====="

    run_tool "$consumer" g++ \
        "${FLAGS[@]}" \
        -flto \
        -fuse-linker-plugin \
        -nostdlib \
        -nostartfiles \
        -Wl,-Ttext=0x80010000 \
        -Wl,-e,_start \
        -v \
        main.o libprobe.a \
        -o probe.elf || return 1

    echo "===== ELF VALIDATION ====="

    "$LINUX/bin/$TRIPLE-readelf" \
        -h probe.elf || return 1

    "$LINUX/bin/$TRIPLE-size" \
        probe.elf || return 1

    "$LINUX/bin/$TRIPLE-nm" \
        -u probe.elf > undefined.txt || return 1

    if [[ -s undefined.txt ]]; then
        cat undefined.txt
        return 1
    fi

    "$LINUX/bin/$TRIPLE-objdump" \
        -d probe.elf > disassembly.txt || return 1

    cat disassembly.txt

    "$LINUX/bin/$TRIPLE-nm" \
        probe.elf > symbols.txt || return 1

    if grep -Eq "[[:space:]]calculate$" symbols.txt; then
        echo "ERROR: calculate was not eliminated by LTO"
        return 1
    fi

    echo "===== LTO OPTIMIZATION: PASS ====="

    return 0
}

echo "producer,consumer,objects,status" > "$WORK/results.csv"

for producer in linux windows; do
    for consumer in linux windows; do
        for objects in SLIM FAT; do

            name="$producer-$consumer-$objects"

            echo
            echo "===== $name ====="

            if (
                run_case "$producer" "$consumer" "$objects"
            ) > "$WORK/$name.log" 2>&1
            then
                echo "$producer,$consumer,$objects,PASS" \
                    >> "$WORK/results.csv"

                echo "PASS"
            else
                echo "$producer,$consumer,$objects,FAIL" \
                    >> "$WORK/results.csv"

                tail -n 40 "$WORK/$name.log"
            fi

        done
    done
done

echo
echo "===== FINAL RESULTS ====="

cat "$WORK/results.csv"

if grep -q ",FAIL$" "$WORK/results.csv"; then
    exit 1
fi

echo "===== CANADIAN PS1 LTO MATRIX: PASS ====="
