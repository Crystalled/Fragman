# Native dependencies

Binaries are not stored in the repository.

**Linux**: `packaging/build-libobs-linux.sh` builds `libobs/`.

**Windows x64**:

```text
libobs/
  include/
  lib/obs.lib
  bin/                  obs.dll, its runtime DLLs, obs-ffmpeg-mux.exe
  obs-plugins/64bit/    win-capture, win-wasapi, obs-nvenc, enc-amf, obs-qsv11, obs-ffmpeg, graphics-hook64
  data/
libmpv/
  include/mpv/
  lib/mpv.lib
  bin/libmpv-2.dll
ffmpeg/
  bin/ffmpeg.exe, ffprobe.exe
```
