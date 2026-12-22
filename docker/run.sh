#!/usr/bin/env bash
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
version=${1:-22.04}
case "$version" in 22.04|24.04) ;; *) echo 'Usage: bash docker/run.sh {22.04|24.04} [command ...]' >&2; exit 2;; esac
if (($#)); then shift; fi
if (($# == 0)); then set -- bash; fi
engine=(docker)
if ! docker info >/dev/null 2>&1; then engine=(sudo docker); fi
variant=${ALPHA_DOCKER_VARIANT:-legacy}
case "$variant" in
    legacy) dockerfile=Ubuntu.Dockerfile; suffix= ;;
    managed) dockerfile=Ubuntu.Managed.Dockerfile; suffix=-managed ;;
    *) echo "Invalid ALPHA_DOCKER_VARIANT: $variant" >&2; exit 2 ;;
esac
image="alphaengine-ubuntu${suffix}:$version"
project=$(printf '%s' "$root" | sha256sum | cut -c1-12)
volume="alphaengine-${project}-ubuntu-${version}${suffix}"
"${engine[@]}" build --build-arg "UBUNTU_VERSION=$version" -t "$image" -f "$root/docker/$dockerfile" "$root/docker"
flags=()
if [[ -t 0 && -t 1 ]]; then flags=(-it); fi
exec "${engine[@]}" run --rm --name "$volume" "${flags[@]}" \
    --mount "type=bind,source=$root,target=/host-source,readonly" \
    --mount "type=volume,source=$volume,target=/workspace" \
    -e "ALPHA_UID=$(id -u)" -e "ALPHA_GID=$(id -g)" \
    "$image" "$@"
