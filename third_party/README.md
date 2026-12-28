# Native dependencies

Binaries are not stored in the repository. Both scripts download pinned versions and verify them.

| Platform | Command | Result |
| --- | --- | --- |
| Windows x64 | `packaging\fetch-deps.ps1` (x64 Visual Studio developer shell, 7-Zip) | `libobs/`, `libmpv/`, `ffmpeg/` |
| Linux x86_64 | `packaging/build-libobs-linux.sh` | `libobs/` (libmpv and FFmpeg come from the distribution) |

`monocypher/` is the only library kept here as source, unmodified.

Versions and licenses are listed in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
