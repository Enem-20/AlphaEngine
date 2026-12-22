#!/usr/bin/env bash

set -Eeuo pipefail

ROOT="$(git rev-parse --show-toplevel)"

WORK="$ROOT/build/validation/ps1-fat-sdk-consumer"
PROJECT="$WORK/project"

SDK="$ROOT/build/validation/ps1-sdk-fat-lto/install"
CONFIG="$SDK/lib/cmake/AlphaEngine"

MODERN="$ROOT/build/tools/lto/linux-ps1/install"

LEGACY="$HOME/.cache/alphaengine/toolchains/v2/eb866f16b6befbabd3050aa3d2f0a715fc874997399f9eaba215dcc0fb7e67bd/install"

PS1SDK="$ROOT/build/tools/ps1/PSn00bSDK-0.24-Linux"

test -f "$PROJECT/CMakeLists.txt"
test -f "$CONFIG/AlphaEngineConfig.cmake"
test -f "$SDK/lib/libAlphaEngine.a"

RESULTS="$WORK/results.csv"

echo "profile,text,data,bss,total,elf_bytes,exe_bytes,image_bytes" > "$RESULTS"

find_artifact()
{
    local directory="$1"
    local extension="$2"
    local artifact

    artifact="$(find "$directory" \
        -maxdepth 1 \
        -type f \
        -name "*.$extension" \
        -print -quit)"

    if [[ -z "$artifact" && -d "$directory/bin" ]]; then

        artifact="$(find "$directory/bin" \
            -maxdepth 1 \
            -type f \
            -name "*.$extension" \
            -print -quit)"

    fi

    if [[ -z "$artifact" ]]; then
        echo "Artifact not found: $directory (*.$extension)" >&2
        return 1
    fi

    printf "%s\n" "$artifact"
}

for profile in MODERN-ON MODERN-OFF LEGACY-AUTO; do

    case "$profile" in

        MODERN-ON)
            PREFIX="$MODERN"
            MODE=ON
            EXPECTED=ON
            ;;

        MODERN-OFF)
            PREFIX="$MODERN"
            MODE=OFF
            EXPECTED=OFF
            ;;

        LEGACY-AUTO)
            PREFIX="$LEGACY"
            MODE=AUTO
            EXPECTED=OFF
            ;;

    esac

    BUILD="$WORK/$profile"

    echo
    echo "===== $profile ====="

    cmake \
        -S "$PROJECT" \
        -B "$BUILD" \
        -G Ninja \
        --fresh \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PROJECT_INCLUDE_BEFORE="$CONFIG/PlayStation.cmake" \
        -DAlphaEngine_DIR="$CONFIG" \
        -DALPHA_PLATFORM=PS1 \
        -DALPHA_PS1_CXX26=ON \
        -DALPHA_BUILD_PS1_GCC=OFF \
        -DALPHA_FETCH_PS1_SDK=OFF \
        -DALPHA_PS1_SDK="$PS1SDK" \
        -DALPHA_PS1_GXX="$PREFIX/bin/mipsel-none-elf-g++" \
        -DALPHA_PS1_STDLIB="$PREFIX/runtime" \
        -DALPHA_OPTIMIZATION=AUTO \
        -DALPHA_LTO="$MODE" \
        -DALPHA_LTO_OBJECTS=FAT \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
        -DBUILD_TESTING=ON

    cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- \
        --build "$BUILD" \
        --optimization=-Os \
        --lto "$EXPECTED" \
        --objects FAT

    cmake --build "$BUILD" --parallel 8

    ctest \
        --test-dir "$BUILD" \
        --output-on-failure \
        --no-tests=error

    ELF="$(find_artifact "$BUILD" elf)"
    EXE="$(find_artifact "$BUILD" exe)"
    CUE="$(find_artifact "$BUILD" cue)"
    BIN="${CUE%.cue}.bin"

    test -f "$BIN"

    NM="$PREFIX/bin/mipsel-none-elf-nm"
    SIZE="$PREFIX/bin/mipsel-none-elf-size"

    "$NM" -u "$ELF" > "$BUILD/undefined.txt"

    test ! -s "$BUILD/undefined.txt"

    ninja -C "$BUILD" -t commands \
        > "$BUILD/ninja-commands.txt"

    cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- link "$BUILD/ninja-commands.txt" "$ELF" "$EXPECTED"

    echo
    echo "===== ELF SIZE ====="

    "$SIZE" "$ELF"

    read -r TEXT DATA BSS TOTAL REST \
        < <("$SIZE" "$ELF" | tail -n 1)

    ELF_BYTES="$(stat -c %s "$ELF")"
    EXE_BYTES="$(stat -c %s "$EXE")"
    IMAGE_BYTES="$(stat -c %s "$BIN")"

    echo "$profile,$TEXT,$DATA,$BSS,$TOTAL,$ELF_BYTES,$EXE_BYTES,$IMAGE_BYTES" \
        >> "$RESULTS"

    printf "%s\n" "$CUE" > "$BUILD/game-cue.path"

    echo
    echo "ELF: $ELF"
    echo "EXE: $EXE"
    echo "CUE: $CUE"
    echo "BIN: $BIN"

    echo "===== $profile: PASS ====="

done

echo
echo "===== RESULTS ====="

cat "$RESULTS"

echo
echo "===== FAT SDK CONSUMER: PASS ====="
