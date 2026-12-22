#!/usr/bin/env bash

set -Eeuo pipefail

trap "echo ERROR: line \$LINENO, exit code \$?" ERR

ROOT="$(git rev-parse --show-toplevel)"

TOOLS="$ROOT/cmake/toolchains"
FORMAT=$(cmake -P "$TOOLS/Release.cmake" -- format)
STAGING="${1:-$ROOT/build/tools/lto/release-staging/$FORMAT}"
PACKAGES="${2:-$ROOT/build/packages/v2-lto}"

export WINEPREFIX="$HOME/.wine-alphaengine"
export WINEDEBUG=-all
export LC_ALL=C

mkdir -p "$PACKAGES"

echo "===== TOOLCHAIN REGRESSION TESTS ====="

for test in \
    toolchain_identity \
    toolchain_manifest \
    toolchain_package_v2
do
    cmake -P "$ROOT/tests/$test/Test.cmake"
done

for host in Linux Windows; do

    HOST_ID="${host,,}-x86_64"

    for target in linux windows ps1; do

        case "$target" in
            linux)
                TARGET_ID=linux-x86_64
                ;;
            windows)
                TARGET_ID=windows-x86_64
                ;;
            ps1)
                TARGET_ID=ps1-mipsel
                ;;
        esac

        PREFIX="$STAGING/${host,,}-$target-stripped"

        ARCHIVE="$PACKAGES/gcc-16.2.0-$HOST_ID-$TARGET_ID-$FORMAT.tar.gz"

        echo
        echo "===== PACKAGE $HOST_ID -> $TARGET_ID ====="

        test -d "$PREFIX"

        if [[ -e "$ARCHIVE" ]]; then

            echo "Package already exists: $ARCHIVE"

            test -s "$ARCHIVE.sha256"

            expected="$(cat "$ARCHIVE.sha256")"

            printf "%s  %s\n" "$expected" "$ARCHIVE" |
                sha256sum -c -

            cmake -P "$TOOLS/Release.cmake" -- compare "$PREFIX" "$ARCHIVE"

            continue

        fi

        echo "===== PORTABILITY ====="

        args=()

        if [[ "$host" == Windows ]]; then
            args+=(--windows)
        fi

        cmake -P "$TOOLS/Release.cmake" -- check \
            "$PREFIX" "${args[@]}"

        echo "===== GENERATE MANIFEST ====="

        reference=()
        if [[ "$host" == Windows ]]; then
            reference=(--lto-reference "$STAGING/linux-$target-stripped")
        fi
        cmake -P "$TOOLS/Release.cmake" -- manifest \
            "$PREFIX" \
            "$TARGET_ID" \
            --host "$host" "${reference[@]}"

        echo "===== CONTENT VALIDATION ====="

        cmake -P "$TOOLS/Release.cmake" -- verify \
            "$PREFIX" \
            --require-lto

        echo "===== EXPORT PACKAGE ====="

        cmake \
            "-DALPHA_EXPORT_ROOT=$PREFIX" \
            "-DALPHA_EXPORT_ARCHIVE=$ARCHIVE" \
            -P "$TOOLS/ExportToolchain.cmake"

        test -s "$ARCHIVE"
        test -s "$ARCHIVE.sha256"

        echo "===== VERIFY ARCHIVE ====="

        expected="$(cat "$ARCHIVE.sha256")"

        printf "%s  %s\n" "$expected" "$ARCHIVE" |
            sha256sum -c -

        gzip -t "$ARCHIVE"

        ls -lh "$ARCHIVE"

        echo "===== PACKAGE $HOST_ID -> $TARGET_ID: PASS ====="

    done

done

echo
echo "===== GENERATE RELEASE LOCK ====="

cmake -P "$TOOLS/Release.cmake" -- lock \
    "$PACKAGES" \
    "$PACKAGES/Toolchains.v2.lock.json"

cmake "-DPACKAGES=$PACKAGES" -P "$ROOT/tests/toolchain_resolver_v2/Test.cmake"

echo
echo "===== PACKAGE SUMMARY ====="

du -sh "$PACKAGES"

ls -lh "$PACKAGES"/*.tar.gz

echo
echo "===== ALL SIX RELEASE PACKAGES: PASS ====="
