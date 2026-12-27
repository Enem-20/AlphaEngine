#!/usr/bin/env bash
set -Eeuo pipefail
trap 'echo "ERROR line $LINENO" >&2' ERR
cd "$(dirname "$0")/../.."
ROOT=$PWD
SOURCE="${1:-$ROOT/build/projects/PortableManagedGame}"
PACKAGES="${2:-$ROOT/build/packages/v2-lto}"
WORK="$ROOT/build/windows-host-environment"
CMAKE="$WORK/cmake/cmake-4.2.0-windows-x86_64/bin/cmake.exe"
NINJA="$WORK/ninja/ninja.exe"
export WINEPREFIX="${WINEPREFIX:-$HOME/.wine-alphaengine}" WINEDEBUG=-all LC_ALL=C
wp(){ local p; p=$(winepath -w "$1") || return; p=${p%$'\r'}; printf '%s' "${p//\\//}"; }
for f in "$CMAKE" "$NINJA" "$SOURCE/CMakePresets.json"; do test -f "$f"; done
mkdir -p "$ROOT/build/validation"
DEST=$(mktemp -d "$ROOT/build/validation/managed-windows.XXXXXXXX")
mkdir -p "$DEST/project"
rsync -a --exclude='/build/' --exclude='/CMakeUserPresets.json' --exclude='/.git/' "$SOURCE/" "$DEST/project/"
ALPHA_TOOLCHAIN_V2_PACKAGES=$(wp "$PACKAGES")
CACHE=${3:-$(mktemp -d "$WINEPREFIX/drive_c/users/$USER/AppData/Local/alphaengine-test.XXXXXXXX")}
ALPHA_TOOLCHAIN_V2_CACHE=$(wp "$CACHE")
export ALPHA_TOOLCHAIN_V2_PACKAGES ALPHA_TOOLCHAIN_V2_CACHE
echo "Windows cache: $ALPHA_TOOLCHAIN_V2_CACHE"
echo "Linux cache location: $CACHE"
# Wine translates WINEPATH into the Windows process PATH.
export WINEPATH="$(wp "$(dirname "$NINJA")");$(wp "$(dirname "$CMAKE")")"
cd "$DEST/project"
echo "Windows test project: $PWD"
wine "$CMAKE" --version
wine "$NINJA" --version
wine "$CMAKE" --list-presets
for config in debug release; do
 for target in windows linux ps1; do
  preset="$target-$config"
  echo "===== WINDOWS HOST / $preset ====="
  wine "$CMAKE" --preset "$preset" "-DCMAKE_EXE_LINKER_FLAGS=-v" "-DCMAKE_MAKE_PROGRAM:FILEPATH=$(wp "$NINJA")"
  game=$(sed -n 's/^CMAKE_PROJECT_NAME:STATIC=//p' "build/$preset/CMakeCache.txt" | tr -d '\r')
  test -n "$game"
  if [[ $config == release ]]; then
   grep -Eq '^[[:space:]]*FLAGS =.* -flto([=[:space:]]|$)' "build/$preset/build.ninja"
   for flag in -fno-fat-lto-objects --param=ggc-min-expand=35 --param=ggc-min-heapsize=65536; do
    grep -Eq "^[[:space:]]*FLAGS =.* $flag([[:space:]]|$)" "build/$preset/build.ninja"
   done
   if grep -Eq '^[[:space:]]*FLAGS =.* -ffat-lto-objects([[:space:]]|$)' "build/$preset/build.ninja"; then
    echo "Unexpected FAT objects in $preset" >&2
    exit 1
   fi
  elif grep -Eq '(^|[[:space:]])-flto([=[:space:]]|$)' "build/$preset/build.ninja"; then
   echo "Unexpected LTO in $preset" >&2
   exit 1
  fi
  log="$DEST/$preset.log"
  wine "$CMAKE" --build --preset "$preset" --parallel 8 2>&1 | tee "$log"
  if [[ $config == release ]]; then
   grep -Eq 'lto1[.]exe .* -fwpa([=[:space:]]|$)' "$log"
   grep -Eq 'lto1[.]exe .* -fltrans([[:space:]]|$)' "$log"
  elif grep -q 'lto1[.]exe ' "$log"; then
   echo "Unexpected LTO execution in $preset" >&2
   exit 1
  fi
  case "$target" in
   windows) artifact="build/$preset/bin/$game.exe";;
   linux) artifact="build/$preset/bin/$game";;
   ps1)
    wine "${CMAKE%/*}/ctest.exe" --preset "$preset" --output-on-failure
    artifact="build/$preset/$game.bin"
    for ext in elf exe cue; do test -s "build/$preset/$game.$ext"; done
    test "$(head -c8 "build/$preset/$game.exe")" = "PS-X EXE";;
  esac
  test -s "$artifact"
  file "$artifact"
  stat -c '%n %s bytes' "$artifact"
  echo "===== $preset: PASS ====="
 done
done
echo '===== WINDOWS HOST MANAGED MATRIX: PASS ====='
