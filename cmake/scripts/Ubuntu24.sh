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
    --toolchain-ppa) printf 'The managed compiler no longer requires a PPA.\n' ;;
    '') ;;
    *) fail "$usage" ;;
esac

source /etc/os-release
[[ $ID == ubuntu && ${VERSION_ID:-} == 24.04 && $(dpkg --print-architecture) == amd64 ]] ||
    fail 'Ubuntu 24.04 amd64 is required.'
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.."

missing=$(bash cmake/host-tools/MissingAptPackages.sh dpkg-query git cmake ca-certificates)
[[ -n $missing ]] || exit 0
mapfile -t packages <<< "$missing"
admin=()
if (( EUID != 0 )); then admin=(sudo); fi
"${admin[@]}" apt-get update
"${admin[@]}" apt-get install -y --no-remove --no-install-recommends "${packages[@]}"
