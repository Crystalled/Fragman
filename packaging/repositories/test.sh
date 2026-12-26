#!/bin/sh
# Installs Fragman from the repository at $1 the way a user would. Runs in a fresh container.
set -eux
url="$1"
version="$2"

if command -v apt-get >/dev/null; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -q
    apt-get install -yq curl ca-certificates
    install -d /etc/apt/keyrings
    curl -fsSL -o /etc/apt/keyrings/fragman.asc "$url/fragman.asc"
    curl -fsSL -o /etc/apt/sources.list.d/fragman.sources "$url/deb/fragman.sources"
    apt-get update
    apt-cache policy fragman
    apt-get install -yq fragman
elif command -v dnf >/dev/null; then
    curl -fsSL -o /etc/yum.repos.d/fragman.repo "$url/rpm/fragman.repo"
    dnf install -y fragman
else
    zypper --non-interactive addrepo "$url/rpm/fragman-zypper.repo"
    zypper --non-interactive --gpg-auto-import-keys refresh fragman
    zypper --non-interactive install fragman
fi

QT_QPA_PLATFORM=offscreen fragman --version | grep -F "$version"
