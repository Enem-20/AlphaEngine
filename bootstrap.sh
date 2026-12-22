#!/usr/bin/env bash
# One-command entry point for a Git checkout on Ubuntu 24.04.
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
if (( $# > 1 )) || [[ ! ${1-dev} =~ ^[a-zA-Z0-9][a-zA-Z0-9_-]*$ ]]; then
    printf 'Usage: ./bootstrap.sh [workflow-preset]\n' >&2
    exit 2
fi
version=$(cmake --version 2>/dev/null || true)
if [[ ! $version =~ ^cmake\ version\ ([0-9]+)\.([0-9]+) ]] ||
   (( BASH_REMATCH[1] < 3 || (BASH_REMATCH[1] == 3 && BASH_REMATCH[2] < 28) )); then
    bash cmake/scripts/Ubuntu24.sh
fi
cmake -P cmake/scripts/superbuild/PreparePresets.cmake
exec cmake --workflow --preset "${1-dev}"
