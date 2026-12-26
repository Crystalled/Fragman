#!/bin/sh
set -eu

base="${FRAGMAN_URL:-https://github.com/Crystalled/Fragman/releases/latest/download}"
kind="${1:-auto}"

die() {
    printf '%s\n' "$1" >&2
    exit 1
}

[ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ] || die "Fragman requires Linux x86_64."
command -v curl >/dev/null || die "curl is required."
command -v sha256sum >/dev/null || die "sha256sum is required."

if [ "$kind" = auto ]; then
    if command -v pacman >/dev/null; then kind=pacman
    elif command -v apt-get >/dev/null; then kind=apt
    elif command -v dnf >/dev/null; then kind=dnf
    elif command -v zypper >/dev/null; then kind=zypper
    else kind=appimage
    fi
fi

case "$kind" in
    pacman) file=fragman-x86_64.pkg.tar.zst ;;
    apt) file=fragman-amd64.deb ;;
    dnf | zypper) file=fragman-x86_64.rpm ;;
    appimage | --appimage) kind=appimage file=Fragman-x86_64.AppImage ;;
    *) die "Usage: install.sh [--appimage]" ;;
esac

if [ "$(id -u)" -eq 0 ]; then root=''; else root=sudo; fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM
chmod 755 "$tmp"

curl -fL --retry 3 --progress-bar -o "$tmp/$file" "$base/$file"
curl -fsSL --retry 3 -o "$tmp/SHA256SUMS" "$base/SHA256SUMS"
(cd "$tmp" && grep "  $file\$" SHA256SUMS | sha256sum -c - >/dev/null) || die "Checksum mismatch: $file"

case "$kind" in
    pacman) $root pacman -U --noconfirm "$tmp/$file" ;;
    apt)
        $root apt-get update
        $root apt-get install -y "$tmp/$file"
        ;;
    dnf) $root dnf install -y --nogpgcheck "$tmp/$file" ;;
    zypper) $root zypper --non-interactive install --allow-unsigned-rpm "$tmp/$file" ;;
    appimage)
        mkdir -p "$HOME/.local/bin"
        install -m 755 "$tmp/$file" "$HOME/.local/bin/fragman"
        # Its name up to 0.1.4.
        rm -f "$HOME/.local/bin/clipstudio"
        printf 'Installed: %s\n' "$HOME/.local/bin/fragman"
        exit 0
        ;;
esac
printf 'Installed: fragman\n'
