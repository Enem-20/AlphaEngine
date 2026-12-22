#!/usr/bin/env bash
set -euo pipefail
version=3.31.6
case $(uname -m) in
    x86_64|aarch64) arch=$(uname -m) ;;
    *) echo "No CMake archive for this architecture" >&2; exit 1 ;;
esac
name="cmake-$version-linux-$arch.tar.gz"
url="https://github.com/Kitware/CMake/releases/download/v$version"
work=$(mktemp -d)
cd "$work"
curl -fsSL --retry 3 "$url/$name" -o "$name"
curl -fsSL --retry 3 "$url/cmake-$version-SHA-256.txt" -o checksums
grep -F "  $name" checksums | sha256sum -c -
mkdir -p /opt/alpha-tools
tar -xzf "$name" --strip-components=1 -C /opt/alpha-tools
cd /
rm -rf -- "$work"
