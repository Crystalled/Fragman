<div align="center">

<img src="assets/icon.svg" width="88" alt="ClipStudio">

# ClipStudio

Windows ve Linux için anlık tekrar, kayıt, ekran görüntüsü ve klip düzenleme.

[![Windows 10+](https://img.shields.io/badge/Windows-10%2B-1ED760?style=flat-square&labelColor=121212)](https://github.com/Crystalled/ClipStudio/releases/latest)
[![Linux x86_64](https://img.shields.io/badge/Linux-x86__64-1ED760?style=flat-square&labelColor=121212)](https://github.com/Crystalled/ClipStudio/releases/latest)
[![License: GPL v3+](https://img.shields.io/badge/License-GPL_v3+-1ED760?style=flat-square&labelColor=121212)](LICENSE)
[![Build](https://github.com/Crystalled/ClipStudio/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Crystalled/ClipStudio/actions/workflows/build.yml)

[English](README.md) · **Türkçe**

<img src="assets/screenshot.png" width="860" alt="ClipStudio ana ekranı">

</div>

## Özellikler

- **Anlık Tekrar**, oyunun son anlarını hazırda tutar ve bir kısayolla kaydeder.
- **Kayıt** ekran kartınızı kullanır: Windows'ta NVENC, AMF ve Quick Sync, Linux'ta VAAPI.
- **Ekran görüntüsü** tam ekrandan veya seçtiğiniz bölgeden alınır.
- **Düzenleyici** ile kırpın, kesin, yer imi ekleyin; MP4, WebP veya GIF olarak, isterseniz hedef dosya boyutuyla dışa aktarın.
- **Kütüphane** arama, favoriler ve depolama kotası sunar.
- **Otomatik güncelleme** Windows'ta ve AppImage'da yalnızca değişen dosyaları indirir ve bir sonraki açılışta kurar. İsterseniz kapatabilirsiniz.
- **Her şey yereldir.** Klipleriniz bilgisayarınızda kalır. Arayüz Türkçe ve İngilizcedir.

## İndir

| Platform | Dosya |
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

**Linux** (dağıtımınıza uygun paketi seçer)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/ClipStudio/main/install.sh | sh
```

**AppImage** (root gerekmez)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/ClipStudio/main/install.sh | sh -s -- --appimage
```

## Derleme

```sh
packaging/build-packages.sh
```

```powershell
packaging\fetch-deps.ps1
packaging\build-installer.ps1
```

Linux derlemesi için Docker veya Podman gerekir. Windows derlemesi için Visual Studio 2022, Qt 6.8, vcpkg, 7-Zip ve Inno Setup 6.7+ gerekir; betikleri `VCPKG_ROOT` ve `CMAKE_PREFIX_PATH` (Qt) tanımlı bir x64 geliştirici PowerShell penceresinde çalıştırın.

## Lisans

[GPL-3.0-or-later](LICENSE). ClipStudio; OBS Studio, mpv, FFmpeg, Qt ve [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) dosyasında listelenen diğer açık kaynak projeleri kullanır.
