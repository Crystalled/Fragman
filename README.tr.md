<div align="center">

<img src="assets/icon.svg" width="88" alt="Fragman">

# Fragman

Windows ve Linux için açık kaynak oyun klibi kaydedici: anlık tekrar, kayıt, ekran görüntüsü ve düzenleme.

[![Windows 10+](https://img.shields.io/badge/Windows-10%2B-ffd84a?style=flat-square&labelColor=0c0c0d)](https://github.com/Crystalled/Fragman/releases/latest)
[![Linux x86_64](https://img.shields.io/badge/Linux-x86__64-ffd84a?style=flat-square&labelColor=0c0c0d)](https://github.com/Crystalled/Fragman/releases/latest)
[![License: GPL v3+](https://img.shields.io/badge/License-GPL_v3+-ffd84a?style=flat-square&labelColor=0c0c0d)](LICENSE)
[![Build](https://github.com/Crystalled/Fragman/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Crystalled/Fragman/actions/workflows/build.yml)

[English](README.md) · **Türkçe**

<img src="assets/screenshots/demo.webp" width="860" alt="Bir klibi açma, dalga formunda kırpma ve kopyalama">

</div>

## Özellikler

- Oyunun son anlarını tek kısayolla kaydeder
- Video kaydı ve ekran görüntüsü alır
- Oyun, sesli sohbet ve mikrofon ayrı ses kanallarında durur
- Klipleri kırpar, birleştirir, 10, 20 veya 50 MB'a sığdırıp kopyalar
- Klipler diğer uygulamalara sürüklenebilir
- Her oyun için ayrı ayar yapılabilir
- Silinenler 30 gün çöp kutusunda kalır
- Hesap ve reklam yok, klipler bilgisayarınızda kalır

| Kısayol | İşlem |
| --- | --- |
| `Alt+Insert` | Klibi kaydet |
| `Alt+Shift+Insert` | İki kat uzun klip kaydet |
| `Alt+PageUp` | Anlık tekrarı aç veya kapat |
| `Alt+PageDown` | Video kaydını başlat veya durdur |
| `Alt+Shift+S` | Seçili alanın görüntüsünü al |

Hepsi ayarlardan değiştirilebilir.

| Ana sayfa | Klipler |
| --- | --- |
| <img src="assets/screenshots/home-tr.webp" alt="Son oturumu gösteren ana sayfa"> | <img src="assets/screenshots/clips-tr.webp" alt="Klip kütüphanesi"> |

<img src="assets/screenshots/focus-tr.webp" alt="Dalga formunda aralığı seçilmiş bir klip">

## İndir

| Platform | Dosya |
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

**Linux** (dağıtımınıza uygun paketi seçer)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/Fragman/main/install.sh | sh
```

**AppImage** (root gerekmez)

```sh
curl -fsSL https://raw.githubusercontent.com/Crystalled/Fragman/main/install.sh | sh -s -- --appimage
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

[GPL-3.0-or-later](LICENSE). Fragman; OBS Studio, mpv, FFmpeg, Qt ve [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) dosyasında listelenen diğer açık kaynak projeleri kullanır.
