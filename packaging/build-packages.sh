#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APPDIR="${REPO_ROOT}/build/appimage-container/AppDir"
DIST="${REPO_ROOT}/dist"
OUT="${DIST}/release"
VERSION="$(sed -n 's/^project(ClipStudio VERSION \([0-9.]*\).*/\1/p' "${REPO_ROOT}/CMakeLists.txt")"
ENGINE="$(command -v docker || command -v podman)"

"${REPO_ROOT}/packaging/build-appimage.sh" --container --keep-appdir "$@"

STAGE="$(mktemp -d)"
trap 'rm -r -- "${STAGE}"' EXIT
sed 's|^Exec=.*|Exec=/usr/bin/clipstudio|' "${REPO_ROOT}/packaging/clipstudio.desktop" > "${STAGE}/clipstudio.desktop"
chmod 755 "${STAGE}"
mkdir -p "${OUT}"

nfpm_package() {
    "${ENGINE}" run --rm --user "$(id -u):$(id -g)" \
        -e VERSION="${VERSION}" \
        -v "${APPDIR}:/appdir:ro" -v "${STAGE}:/stage:ro" -v "${OUT}:/out" \
        -v "${REPO_ROOT}/packaging/nfpm.yaml:/nfpm.yaml:ro" \
        goreleaser/nfpm:v2.49.2 package --config /nfpm.yaml --packager "$1" --target "/out/$2"
}

nfpm_package deb clipstudio-amd64.deb
nfpm_package rpm clipstudio-x86_64.rpm
nfpm_package archlinux clipstudio-x86_64.pkg.tar.zst
cp "${DIST}/ClipStudio-${VERSION}-x86_64.AppImage" "${OUT}/ClipStudio-x86_64.AppImage"
cp "${DIST}/update-linux-x86_64.json" "${OUT}/"
if [[ -f "${DIST}/ClipStudio-Setup-${VERSION}.exe" ]]; then
    cp "${DIST}/ClipStudio-Setup-${VERSION}.exe" "${OUT}/ClipStudio-Setup.exe"
fi

cd "${OUT}"
shopt -s nullglob
sha256sum -- *.exe *.AppImage *.deb *.rpm *.zst *.json > SHA256SUMS
ls -lh
