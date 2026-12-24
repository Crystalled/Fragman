<div align="center">

<img src="assets/icon.svg" width="88" alt="ClipStudio">

# ClipStudio

Instant replay, recording, screenshots and clip editing for Windows and Linux.

[![Windows 10+](https://img.shields.io/badge/Windows-10%2B-1ED760?style=flat-square&labelColor=121212)](https://github.com/Crystalled/ClipStudio/releases/latest)
[![Linux x86_64](https://img.shields.io/badge/Linux-x86__64-1ED760?style=flat-square&labelColor=121212)](https://github.com/Crystalled/ClipStudio/releases/latest)
[![License: GPL v3+](https://img.shields.io/badge/License-GPL_v3+-1ED760?style=flat-square&labelColor=121212)](LICENSE)
[![Build](https://github.com/Crystalled/ClipStudio/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Crystalled/ClipStudio/actions/workflows/build.yml)

**English** · [Turkish](README.tr.md)

<img src="assets/screenshot.png" width="860" alt="ClipStudio home screen">

</div>

## Features

- **Instant Replay** keeps the last moments of your game and saves them with a shortcut.
- **Recording** uses your GPU: NVENC, AMF and Quick Sync on Windows, VAAPI on Linux.
- **Screenshots** of the full screen or a selected region.
- **Editor** for trimming, cropping, bookmarks and export to MP4, WebP or GIF, with an optional target file size.
- **Library** with search, favorites and a storage quota.
- **Automatic updates** on Windows and for the AppImage download only what changed and install on the next start. You can turn them off.
- **Local only.** Your clips stay on your computer. The interface is available in English and Turkish.

## Download

| Platform | File |
| --- | --- |
| Windows 10, 11 | [**ClipStudio-Setup.exe**](https://github.com/Crystalled/ClipStudio/releases/latest/download/ClipStudio-Setup.exe) |
| Linux | [**ClipStudio-x86_64.AppImage**](https://github.com/Crystalled/ClipStudio/releases/latest/download/ClipStudio-x86_64.AppImage) |
| Debian 13+ | [clipstudio-amd64.deb](https://github.com/Crystalled/ClipStudio/releases/latest/download/clipstudio-amd64.deb) |
| Fedora, openSUSE | [clipstudio-x86_64.rpm](https://github.com/Crystalled/ClipStudio/releases/latest/download/clipstudio-x86_64.rpm) |
| Arch Linux | [clipstudio-x86_64.pkg.tar.zst](https://github.com/Crystalled/ClipStudio/releases/latest/download/clipstudio-x86_64.pkg.tar.zst) |

**Windows** (PowerShell)

```powershell
irm https://raw.githubusercontent.com/Crystalled/ClipStudio/main/install.ps1 | iex
```

**Linux** (picks the package for your distribution)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/ClipStudio/main/install.sh | sh
```

**AppImage** (no root)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/ClipStudio/main/install.sh | sh -s -- --appimage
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

[GPL-3.0-or-later](LICENSE). ClipStudio uses OBS Studio, mpv, FFmpeg, Qt and other open source projects, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
