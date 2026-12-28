#!/usr/bin/env bash
# Signs update manifests with the project's Ed25519 key, <file>.sig appears next to each.
#
# A new key:   openssl genpkey -algorithm ed25519 -out key.pem
# Public half: openssl pkey -in key.pem -pubout -outform DER | tail -c 32 | base64
# The first belongs into the secret FRAGMAN_UPDATE_SIGNING_KEY, the second into CMakeLists.txt.
set -euo pipefail

if [[ $# -lt 2 ]]; then
    echo "Usage: $(basename "$0") <key.pem> <manifest>..." >&2
    exit 1
fi
KEY="$1"
shift
for manifest in "$@"; do
    openssl pkeyutl -sign -rawin -inkey "${KEY}" -in "${manifest}" | base64 -w0 > "${manifest}.sig"
done
