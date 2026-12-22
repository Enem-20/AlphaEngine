#!/usr/bin/env bash
set -Eeuo pipefail
shopt -s inherit_errexit
trap 'echo "ERROR: line $LINENO, exit code $?" >&2' ERR
ROOT=/home/enem/Projects/cpp/AlphaEngine
cd "$ROOT"
WORK="$ROOT/build/windows-host-environment"
SOURCE="$(cat /tmp/alphaengine-all-project.path)"
PACKAGES="$(cat build/validation/release-packages.path)"
PREFIX="$PACKAGES/windows-x86_64/windows-x86_64/install"
SDK="$ROOT/build/release-sdk-independent/windows-x86_64/install"
HOST="$ROOT/build/release-host-tools"
CMAKE="$WORK/cmake/cmake-4.2.0-windows-x86_64/bin/cmake.exe"
NINJA="$WORK/ninja/ninja.exe"
TRIPLE=x86_64-w64-mingw32
GAME=PortableGameAll_20261219_211443
export WINEPREFIX="$HOME/.wine-alphaengine" WINEDEBUG=-all LC_ALL=C
wp() {
    local converted
    converted=$(winepath -w "$1") || return 1
    converted=${converted%$'\r'}
    converted=${converted//\\//}
    if [[ ! "$converted" =~ ^[A-Za-z]:/ ]]; then
        printf 'Invalid Windows path: %s\n' "$converted" >&2
        return 1
    fi
    printf '%s\n' "$converted"
}
echo '===== VERIFY ENVIRONMENT ====='
for path in "$CMAKE" "$NINJA" "$PREFIX/bin/$TRIPLE-gcc.exe" "$PREFIX/bin/$TRIPLE-g++.exe" "$PREFIX/bin/$TRIPLE-windres.exe" "$HOST/windows-x86_64/bin/AlphaTool.exe" "$SDK/lib/cmake/AlphaEngine/AlphaEngineConfig.cmake"; do
    test -f "$path"
    echo "FOUND: $path"
done
wine "$PREFIX/bin/$TRIPLE-g++.exe" --version
wine "$PREFIX/bin/$TRIPLE-g++.exe" -dumpmachine
for mode in ON OFF; do
    BUILD="$ROOT/build/validation/windows-host/windows-x86_64-$mode"
    mkdir -p "$BUILD"
    echo "===== WINDOWS HOST / WINDOWS TARGET / LTO $mode ====="
    WIN_PATH_1=$(wp "$SOURCE")
    WIN_PATH_2=$(wp "$BUILD")
    WIN_PATH_3=$(wp "$NINJA")
    WIN_PATH_4=$(wp "$PREFIX/bin/$TRIPLE-gcc.exe")
    WIN_PATH_5=$(wp "$PREFIX/bin/$TRIPLE-g++.exe")
    WIN_PATH_6=$(wp "$PREFIX/bin/$TRIPLE-windres.exe")
    WIN_PATH_8=$(wp "$SDK/lib/cmake/AlphaEngine")
    WIN_PATH_9=$(wp "$SDK")
    WIN_PATH_10=$(wp "$HOST")
    WIN_PATH_11=$(wp "$HOST/windows-x86_64")
    WIN_PATH_12=$(wp "$HOST/windows-x86_64/bin")
    printf "Windows source: %s\n" "$WIN_PATH_1"
    wine "$CMAKE" --fresh -S "${WIN_PATH_1}" -B "${WIN_PATH_2}" -G Ninja \
        "-DCMAKE_MAKE_PROGRAM=${WIN_PATH_3}" \
        "-DCMAKE_C_COMPILER=${WIN_PATH_4}" \
        "-DCMAKE_CXX_COMPILER=${WIN_PATH_5}" \
        "-DCMAKE_RC_COMPILER=${WIN_PATH_6}" \
        "-DAlphaEngine_DIR=${WIN_PATH_8}" \
        "-DCMAKE_PREFIX_PATH=${WIN_PATH_9}" \
        "-DALPHA_HOST_TOOLS_DIR=${WIN_PATH_10}" \
        "-DALPHA_SHADER_TOOLS_DIR=${WIN_PATH_11}" \
        -DCMAKE_BUILD_TYPE=Release -DALPHA_PLATFORM=Windows \
        -DALPHA_OPTIMIZATION=AUTO "-DALPHA_LTO=$mode" \
        -DALPHA_LTO_OBJECTS=FAT -DALPHA_LUA_HINTS=OFF \
        -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    MAKE=unavailable-make.exe wine "$CMAKE" --build "${WIN_PATH_2}" --parallel 8
    wine "$NINJA" -C "${WIN_PATH_2}" -t commands > "$BUILD/commands.txt"
    cmake -P "$ROOT/tests/toolchain_lto/VerifyFlags.cmake" -- windows "$BUILD/commands.txt" "${WIN_PATH_12}"
    EXE="$BUILD/bin/$GAME.exe"
    test -s "$EXE"
    file "$EXE"
    stat -c '%s bytes' "$EXE"
    echo "===== WINDOWS HOST / WINDOWS TARGET / LTO $mode: PASS ====="
done
echo '===== WINDOWS NATIVE HOST MATRIX: PASS ====='
