#!/usr/bin/env bash
if [[ ${BASH_SOURCE[0]} != "$0" ]]; then
    printf 'Run this script with bash.\n' >&2
    return 2
fi
set -euo pipefail

fail() {
    printf '%s\n' "$1" >&2
    exit 1
}

usage="bash $0 [--toolchain-ppa]"
(( $# <= 1 )) || fail "$usage"
case ${1:-} in
    --help|-h) printf '%s\n' "$usage"; exit 0 ;;
    --toolchain-ppa|'') ;;
    *) fail "$usage" ;;
esac

source /etc/os-release
[[ $ID == ubuntu && ${VERSION_ID:-} == 24.04 && $(dpkg --print-architecture) == amd64 ]] ||
    fail 'Ubuntu 24.04 amd64 is required.'
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.."

admin=()
if (( EUID != 0 )); then admin=(sudo); fi
"${admin[@]}" apt-get update
compiler=()
if ! command -v gcc-16 >/dev/null || ! command -v g++-16 >/dev/null; then
    compiler=(gcc-16 g++-16)
    if ! apt-get --simulate install "${compiler[@]}" >/dev/null 2>&1; then
        [[ ${1:-} == --toolchain-ppa ]] ||
            fail 'GCC 16 is unavailable. Install it separately or rerun with --toolchain-ppa to add ppa:ubuntu-toolchain-r/test.'
        "${admin[@]}" apt-get install --no-remove software-properties-common
        "${admin[@]}" add-apt-repository --no-update ppa:ubuntu-toolchain-r/test
        "${admin[@]}" apt-get update
    fi
fi

"${admin[@]}" apt-get install --no-remove --no-install-recommends \
    "${compiler[@]}" build-essential ca-certificates ninja-build pkg-config python3-venv \
    glslc libvulkan1 libluajit-5.1-dev luajit libgl-dev libglx-dev libegl-dev libgles-dev \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev \
    libwayland-dev libwayland-bin wayland-protocols libxkbcommon-dev libdecor-0-dev \
    libdrm-dev libgbm-dev libudev-dev libdbus-1-dev libasound2-dev libpulse-dev libpipewire-0.3-dev

has_cmake() {
    command -v "$1" >/dev/null && dpkg --compare-versions "$("$1" --version | awk 'NR == 1 { print $3 }')" ge 3.30
}

cmake=cmake
if ! has_cmake cmake; then
    cmake=build/ubuntu24/bin/cmake
    if ! has_cmake "$cmake"; then
        python3 -I -m venv build/ubuntu24
        build/ubuntu24/bin/python -I -m pip install --only-binary=:all: 'cmake>=3.30,<5'
    fi
fi
printf '\ncd %q && CC=gcc-16 CXX=g++-16 %q --workflow --preset dev\n' "$PWD" "$cmake"
