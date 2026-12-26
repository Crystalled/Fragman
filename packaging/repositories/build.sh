#!/usr/bin/env bash
# Writes the lists that apt, dnf and zypper read. The packages stay in the GitHub release.
# usage: build.sh <folder with the packages of a release> <version> <output folder>
# PAGES_URL is where the output will be served, SIGNING_KEY the GPG key that signs it.
set -euo pipefail

FILES="$(realpath "$1")"
VERSION="$2"
OUT="$(realpath -m "$3")"
PAGES_URL="${PAGES_URL:-https://crystalled.github.io/Fragman}"
RELEASES_URL="${RELEASES_URL:-https://github.com/Crystalled/Fragman/releases}"
: "${SIGNING_KEY:?}"

sign() { gpg --batch --yes --local-user "${SIGNING_KEY}" --digest-algo SHA256 "$@"; }

rm -rf "${OUT}"
mkdir -p "${OUT}/deb/dists/stable/main/binary-amd64" "${OUT}/rpm"
gpg --batch --armor --export "${SIGNING_KEY}" > "${OUT}/fragman.asc"

WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

# apt only knows paths below one address, a mirror list sends it to the release for the package itself.
mkdir -p "${WORK}/download/v${VERSION}"
ln -s "${FILES}/fragman-amd64.deb" "${WORK}/download/v${VERSION}/"
(cd "${WORK}" && apt-ftparchive packages download) > "${OUT}/deb/dists/stable/main/binary-amd64/Packages"
gzip -9nk "${OUT}/deb/dists/stable/main/binary-amd64/Packages"
apt-ftparchive \
    -o APT::FTPArchive::Release::Origin=Fragman \
    -o APT::FTPArchive::Release::Label=Fragman \
    -o APT::FTPArchive::Release::Suite=stable \
    -o APT::FTPArchive::Release::Codename=stable \
    -o APT::FTPArchive::Release::Architectures=amd64 \
    -o APT::FTPArchive::Release::Components=main \
    release "${OUT}/deb/dists/stable" > "${WORK}/Release"
mv "${WORK}/Release" "${OUT}/deb/dists/stable/Release"
sign --clearsign --output "${OUT}/deb/dists/stable/InRelease" "${OUT}/deb/dists/stable/Release"
printf '%s\t%s\n' "${PAGES_URL}/deb/" type:index "${RELEASES_URL}/" type:deb > "${OUT}/deb/mirrors.txt"
cat > "${OUT}/deb/fragman.sources" <<EOF
Types: deb
URIs: mirror+${PAGES_URL}/deb/mirrors.txt
Suites: stable
Components: main
Architectures: amd64
Signed-By: /etc/apt/keyrings/fragman.asc
EOF

mkdir "${WORK}/rpm"
ln -s "${FILES}/fragman-x86_64.rpm" "${WORK}/rpm/"
createrepo_c --quiet --baseurl "${RELEASES_URL}/" --location-prefix "download/v${VERSION}" --outputdir "${OUT}/rpm" "${WORK}/rpm"
sign --armor --detach-sign --output "${OUT}/rpm/repodata/repomd.xml.asc" "${OUT}/rpm/repodata/repomd.xml"
cp "${OUT}/fragman.asc" "${OUT}/rpm/repodata/repomd.xml.key"
cat > "${OUT}/rpm/fragman.repo" <<EOF
[fragman]
name=Fragman
baseurl=${PAGES_URL}/rpm/
enabled=1
autorefresh=1
gpgcheck=0
repo_gpgcheck=1
gpgkey=${PAGES_URL}/fragman.asc
EOF
# zypper ignores the address of a package and looks for it below every baseurl instead.
# With signed lists it accepts packages without a signature of their own.
cat > "${OUT}/rpm/fragman-zypper.repo" <<EOF
[fragman]
name=Fragman
baseurl=${PAGES_URL}/rpm/
        ${RELEASES_URL}/
enabled=1
autorefresh=1
gpgcheck=1
gpgkey=${PAGES_URL}/fragman.asc
EOF
