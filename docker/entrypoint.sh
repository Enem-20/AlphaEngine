#!/usr/bin/env bash
set -euo pipefail
: "${ALPHA_UID:?}" "${ALPHA_GID:?}"
mkdir -p /workspace /workspace/build /workspace/build/.home
chown "$ALPHA_UID:$ALPHA_GID" /workspace /workspace/build /workspace/build/.home
export HOME=/workspace/build/.home
# Keep source writable for GCC prerequisites and generated files, but never modify host checkout.
gosu "$ALPHA_UID:$ALPHA_GID" rsync -a --delete --exclude='/build/' --exclude='/CMakeUserPresets.json' /host-source/ /workspace/
cd /workspace
exec gosu "$ALPHA_UID:$ALPHA_GID" "$@"
