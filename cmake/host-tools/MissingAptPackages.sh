#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C

query=$1
shift
arch=$(dpkg --print-architecture)
[[ -n $arch ]] || exit 1

"$query" -W -f='${Package}\t${Architecture}\t${db:Status-Status}\t${db:Status-Eflag}\t${Provides}\n' |
    awk -F '\t' -v native="$arch" -v requested="$*" '
        ($2 == native || $2 == "all") && $3 == "installed" && $4 == "ok" {
            installed[$1] = 1
            count = split($5, provides, /, */)
            for (i = 1; i <= count; ++i) {
                sub(/ .*/, "", provides[i])
                installed[provides[i]] = 1
            }
        }
        END {
            count = split(requested, packages, " ")
            for (i = 1; i <= count; ++i)
                if (!(packages[i] in installed)) print packages[i]
        }'
