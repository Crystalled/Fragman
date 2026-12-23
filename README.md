<div align="center">

<img src="assets/icon.svg" width="88" alt="ClipStudio">

# ClipStudio

Instant replay, recording, screenshots and clip editing for Windows and Linux.

![Windows 10+](https://img.shields.io/badge/Windows-10%2B-1ED760?style=flat-square&labelColor=121212)
![Linux x86_64](https://img.shields.io/badge/Linux-x86__64-1ED760?style=flat-square&labelColor=121212)

<img src="assets/screenshot.png" width="860" alt="ClipStudio home screen">

</div>

## Download

| Platform | File |
| --- | --- |
| Windows 10, 11 | [**ClipStudio-Setup.exe**](https://github.com/Crystalled/clipfarming/releases/latest/download/ClipStudio-Setup.exe) |
| Linux | [**ClipStudio-x86_64.AppImage**](https://github.com/Crystalled/clipfarming/releases/latest/download/ClipStudio-x86_64.AppImage) |
| Debian 13+, Ubuntu 24.04+ | [clipstudio-amd64.deb](https://github.com/Crystalled/clipfarming/releases/latest/download/clipstudio-amd64.deb) |
| Fedora, openSUSE Tumbleweed | [clipstudio-x86_64.rpm](https://github.com/Crystalled/clipfarming/releases/latest/download/clipstudio-x86_64.rpm) |
| Arch, CachyOS, Manjaro | [clipstudio-x86_64.pkg.tar.zst](https://github.com/Crystalled/clipfarming/releases/latest/download/clipstudio-x86_64.pkg.tar.zst) |

**Windows** (PowerShell)

```powershell
irm https://raw.githubusercontent.com/Crystalled/clipfarming/main/install.ps1 | iex
```

**Linux** (picks the package for your distribution)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/clipfarming/main/install.sh | sh
```

**AppImage** (no root)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/clipfarming/main/install.sh | sh -s -- --appimage
```

## Build

```sh
packaging/build-packages.sh
```

```powershell
powershell -ExecutionPolicy Bypass -File packaging\build-installer.ps1
```

Linux builds need Docker or Podman. Windows builds need the libraries listed in [third_party](third_party/README.md) and Inno Setup 6.7+.
