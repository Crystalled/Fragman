#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APPDIR="${REPO_ROOT}/build/appimage-container/AppDir"
DIST="${REPO_ROOT}/dist"
OUT="${DIST}/release"
VERSION="$(sed -n 's/^project(Fragman VERSION \([0-9.]*\).*/\1/p' "${REPO_ROOT}/CMakeLists.txt")"
ENGINE="$(command -v docker || command -v podman)"

"${REPO_ROOT}/packaging/build-appimage.sh" --container --keep-appdir "$@"

STAGE="$(mktemp -d)"
trap 'rm -r -- "${STAGE}"' EXIT
sed 's|^Exec=.*|Exec=/usr/bin/fragman|' "${REPO_ROOT}/packaging/fragman.desktop" > "${STAGE}/fragman.desktop"
chmod 755 "${STAGE}"
mkdir -p "${OUT}"

nfpm_package() {
    "${ENGINE}" run --rm --user "$(id -u):$(id -g)" \
        -e VERSION="${VERSION}" \
        -v "${APPDIR}:/appdir:ro" -v "${STAGE}:/stage:ro" -v "${OUT}:/out" \
        -v "${REPO_ROOT}/packaging/nfpm.yaml:/nfpm.yaml:ro" \
        goreleaser/nfpm:v2.49.2 package --config /nfpm.yaml --packager "$1" --target "/out/$2"
}

nfpm_package deb fragman-amd64.deb
nfpm_package rpm fragman-x86_64.rpm
nfpm_package archlinux fragman-x86_64.pkg.tar.zst
cp "${DIST}/Fragman-${VERSION}-x86_64.AppImage" "${OUT}/Fragman-x86_64.AppImage"
# AppImages from before the new name download their update under the old one.
cp "${OUT}/Fragman-x86_64.AppImage" "${OUT}/ClipStudio-x86_64.AppImage"
cp "${DIST}/update-linux-x86_64.json" "${OUT}/"
if [[ -f "${DIST}/Fragman-Setup-${VERSION}.exe" ]]; then
    cp "${DIST}/Fragman-Setup-${VERSION}.exe" "${OUT}/Fragman-Setup.exe"
fi

cd "${OUT}"
shopt -s nullglob
sha256sum -- *.exe *.AppImage *.deb *.rpm *.zst *.json > SHA256SUMS
ls -lh
