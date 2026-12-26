<div align="center">

<img src="assets/icon.svg" width="88" alt="Fragman">

# Fragman

Open source game clip recorder for Windows and Linux: instant replay, recording, screenshots and editing.

[![Windows 10+](https://img.shields.io/badge/Windows-10%2B-ffd84a?style=flat-square&labelColor=0c0c0d)](https://github.com/Crystalled/Fragman/releases/latest)
[![Linux x86_64](https://img.shields.io/badge/Linux-x86__64-ffd84a?style=flat-square&labelColor=0c0c0d)](https://github.com/Crystalled/Fragman/releases/latest)
[![License: GPL v3+](https://img.shields.io/badge/License-GPL_v3+-ffd84a?style=flat-square&labelColor=0c0c0d)](LICENSE)
[![Build](https://github.com/Crystalled/Fragman/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Crystalled/Fragman/actions/workflows/build.yml)

**English** · [Turkish](README.tr.md)

<img src="assets/screenshots/demo.webp" width="860" alt="Opening a clip, trimming it on the waveform and copying it">

</div>

## Why Fragman

- **Nothing to sign up for.** No account, no uploads, no ads. Clips are normal video files in your own folder.
- **Quick from moment to message.** Save with a shortcut, drag the ends on the waveform and paste the result into a chat. A 10, 20 or 50 MB limit keeps it small enough to send.
- **Sound you can still change.** Game, voice chat, microphone and everything else are recorded on separate tracks. On Windows each app is sorted into its track automatically, so a call does not end up in the game sound.
- **Light while you play.** Your graphics card does the encoding, and closing the window frees the interface's memory.

## Features

- **Instant replay** keeps the last moments of your game and saves them with a shortcut.
- **Recording** uses your GPU: NVENC, AMF and Quick Sync on Windows, VAAPI on Linux.
- **Screenshots** of the full screen or a selected region, with drawing before you save or copy.
- **Editor** for trimming, cropping, drawing, bookmarks, a volume for each track, and export to MP4, WebP or GIF.
- **Library** with sessions, games, search, favorites, a trash and a storage quota.
- **Settings per game** for clip length, quality, volumes and save folder.
- **Automatic updates** on Windows and for the AppImage download only what changed and install on the next start. You can turn them off.
- **English and Turkish** interface.

| Home | Clips |
| --- | --- |
| <img src="assets/screenshots/home-en.webp" alt="Home page with the latest session"> | <img src="assets/screenshots/clips-en.webp" alt="Clip library"> |

<img src="assets/screenshots/focus-en.webp" alt="A clip with a selected range on the waveform">

## Download

| Platform | File |
| --- | --- |
| Windows 10, 11 | [**Fragman-Setup.exe**](https://github.com/Crystalled/Fragman/releases/latest/download/Fragman-Setup.exe) |
| Linux | [**Fragman-x86_64.AppImage**](https://github.com/Crystalled/Fragman/releases/latest/download/Fragman-x86_64.AppImage) |
| Debian 13+ | [fragman-amd64.deb](https://github.com/Crystalled/Fragman/releases/latest/download/fragman-amd64.deb) |
| Fedora, openSUSE | [fragman-x86_64.rpm](https://github.com/Crystalled/Fragman/releases/latest/download/fragman-x86_64.rpm) |
| Arch Linux | [fragman-x86_64.pkg.tar.zst](https://github.com/Crystalled/Fragman/releases/latest/download/fragman-x86_64.pkg.tar.zst) |

**Windows** (PowerShell)

```powershell
irm https://raw.githubusercontent.com/Crystalled/Fragman/main/install.ps1 | iex
```

**Linux** (picks the package for your distribution)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/Fragman/main/install.sh | sh
```

**AppImage** (no root)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/Fragman/main/install.sh | sh -s -- --appimage
```

## Build

```sh
packaging/build-packages.sh
```

```powershell
packaging\fetch-deps.ps1
packaging\build-installer.ps1
```

Linux builds need Docker or Podman. Windows builds need Visual Studio 2022, Qt 6.8, vcpkg, 7-Zip and Inno Setup 6.7+; run the scripts in an x64 developer PowerShell with `VCPKG_ROOT` and `CMAKE_PREFIX_PATH` (Qt) set.

## License

[GPL-3.0-or-later](LICENSE). Fragman was called ClipStudio up to 0.1.4. It uses OBS Studio, mpv, FFmpeg, Qt and other open source projects, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
