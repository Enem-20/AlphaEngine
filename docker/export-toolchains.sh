#!/usr/bin/env bash

set -Eeuo pipefail

cd "$(dirname "$0")/.."

ROOT="$PWD"
PACKAGES="$ROOT/build/packages/v2"

mkdir -p "$PACKAGES"

export_package()
{
    local target="$1"
    local name="gcc-16.2.0-linux-x86_64-$target.tar.gz"
    local destination="$PACKAGES/$name"
    local stream="$destination.stream"
    local temporary="$destination.part"
    local expected

    echo "===== Exporting $name ====="

    env ALPHA_DOCKER_VARIANT=managed \
        bash docker/run.sh 22.04 bash -c "
set -Eeuo pipefail

archive=/workspace/build/packages/v2/$name

test -s \"\$archive\"

gzip -t \"\$archive\"

echo ALPHA_SHA256_BEGIN
sha256sum \"\$archive\" | cut -d\" \" -f1
echo ALPHA_SHA256_END

echo ALPHA_ARCHIVE_BEGIN
base64 -w 76 \"\$archive\"
echo ALPHA_ARCHIVE_END
" > "$stream"

    expected=$(
        tr -d "\r" < "$stream" |
        sed -n "/^ALPHA_SHA256_BEGIN$/,/^ALPHA_SHA256_END$/p" |
        sed "1d;\$d"
    )

    if [[ ! "$expected" =~ ^[0-9a-f]{64}$ ]]; then
        echo "Invalid archive checksum"
        return 1
    fi

    if [ -f "$destination" ]; then
        if printf "%s  %s\n" "$expected" "$destination" |
            sha256sum -c -; then

            echo "Existing archive verified"
            rm -f -- "$stream"
            return
        fi

        echo "Existing archive differs; refusing overwrite"
        return 1
    fi

    tr -d "\r" < "$stream" |
        sed -n "/^ALPHA_ARCHIVE_BEGIN$/,/^ALPHA_ARCHIVE_END$/p" |
        sed "1d;\$d" |
        base64 -d > "$temporary"

    printf "%s  %s\n" "$expected" "$temporary" |
        sha256sum -c -

    gzip -t "$temporary"

    mv "$temporary" "$destination"

    printf "%s\n" "$expected" > "$destination.sha256"

    rm -f -- "$stream"

    ls -lh "$destination"

    echo "EXPORT PASSED: $target"
}

export_package linux-x86_64
export_package windows-x86_64
export_package ps1-mipsel

echo "===== ALL LINUX PACKAGES EXPORTED ====="
