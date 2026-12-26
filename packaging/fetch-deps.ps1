param(
    [string]$Destination = (Join-Path (Split-Path -Parent $PSScriptRoot) 'third_party'),
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$obsVersion = '33.0.3'
$obsBase = "https://github.com/obsproject/obs-studio/releases/download/$obsVersion"
$downloads = @{
    'obs.zip'        = @("$obsBase/OBS-Studio-$obsVersion-Windows-x64.zip",
        '18a68c325adbda6f6082d5281021a8d1e35a6432842800618e8690b71925c107')
    'obs-src.tar.gz' = @("$obsBase/OBS-Studio-$obsVersion-Sources.tar.gz",
        '784879e4ce0c5cc69a34bb6ae0ed7f0a7c5fad59950ba04c3b43614f1df41a0c')
    'mpv.7z'         = @('https://github.com/shinchiro/mpv-winbuild-cmake/releases/download/20261210/mpv-dev-x86_64-20261210-git-afd386480c.7z',
        '9f7cb0c52e4e1297aa5ab2e33fe59273b81646a8d93b9361042d8d4c875d3af5')
    'ffmpeg.zip'     = @('https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip',
        'b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd')
}
$obsBinaries = @(
    'avcodec-62.dll', 'avdevice-62.dll', 'avfilter-11.dll', 'avformat-62.dll', 'avutil-60.dll', 'libcurl.dll',
    'libobs-d3d11.dll', 'libobs-winrt.dll', 'librist.dll', 'libx264-164.dll', 'obs-amf-test.exe', 'obs-ffmpeg-mux.exe',
    'obs-nvenc-test.exe', 'obs-qsv-test.exe', 'obs.dll', 'srt.dll', 'swresample-6.dll', 'swscale-9.dll',
    'w32-pthreads.dll', 'zlib.dll'
)
$obsPlugins = @('obs-ffmpeg', 'obs-nvenc', 'obs-qsv11', 'obs-x264', 'win-capture', 'win-wasapi')

$present = @('libobs\lib\obs.lib', 'libmpv\lib\mpv.lib', 'ffmpeg\bin\ffmpeg.exe') |
    ForEach-Object { Test-Path (Join-Path $Destination $_) }
if (-not $Force -and $present -notcontains $false) {
    Write-Host 'Dependencies are already in place. Use -Force to fetch them again.'
    return
}
foreach ($tool in 'dumpbin', 'lib') {
    if (-not (Get-Command "$tool.exe" -ErrorAction SilentlyContinue)) {
        throw "$tool.exe not found. Run this from an x64 Visual Studio developer shell."
    }
}
$sevenZip = @((Get-Command 7z.exe -ErrorAction SilentlyContinue).Source, "$env:ProgramFiles\7-Zip\7z.exe") |
    Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $sevenZip) { throw '7-Zip not found. Install it with: winget install 7zip.7zip' }

function New-Directory([string]$path) { New-Item -ItemType Directory -Force -Path $path | Out-Null }

function Expand-WithSevenZip([string]$archive, [string]$target, [string[]]$filter = @()) {
    & $sevenZip x -y "-o$target" $archive @filter | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Could not extract $archive" }
}

function New-ImportLibrary([string]$dll, [string]$output) {
    $exports = dumpbin.exe /nologo /exports $dll |
        ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]{8}\s+(\S+)') { $Matches[1] } }
    if (-not $exports) { throw "No exports found in $dll" }
    $def = Join-Path $work ([IO.Path]::GetFileNameWithoutExtension($output) + '.def')
    @("LIBRARY $([IO.Path]::GetFileName($dll))", 'EXPORTS') + $exports | Set-Content -Encoding ascii $def
    lib.exe /nologo /machine:x64 "/def:$def" "/out:$output" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Could not create $output" }
    Remove-Item ([IO.Path]::ChangeExtension($output, '.exp')) -ErrorAction SilentlyContinue
}

$work = Join-Path ([IO.Path]::GetTempPath()) "fragman-deps-$PID"
New-Directory $work
try {
    foreach ($name in $downloads.Keys) {
        $url, $sha256 = $downloads[$name]
        $file = Join-Path $work $name
        Write-Host "Downloading $([IO.Path]::GetFileName($url))"
        Invoke-WebRequest $url -OutFile $file -UseBasicParsing
        if ((Get-FileHash $file -Algorithm SHA256).Hash -ne $sha256) { throw "Checksum mismatch: $url" }
    }

    Write-Host 'Preparing libobs'
    $obs = Join-Path $work 'obs'
    $libobs = Join-Path $Destination 'libobs'
    Expand-WithSevenZip (Join-Path $work 'obs.zip') $obs
    Remove-Item $libobs -Recurse -Force -ErrorAction SilentlyContinue
    foreach ($dir in 'bin', 'lib', 'include', 'obs-plugins\64bit', 'data\obs-plugins') { New-Directory (Join-Path $libobs $dir) }
    foreach ($file in $obsBinaries) { Copy-Item (Join-Path $obs "bin\64bit\$file") (Join-Path $libobs 'bin') }
    Copy-Item (Join-Path $obs 'data\libobs') (Join-Path $libobs 'data') -Recurse
    foreach ($plugin in $obsPlugins) {
        Copy-Item (Join-Path $obs "core\$plugin\$plugin.dll") (Join-Path $libobs 'obs-plugins\64bit')
        Copy-Item (Join-Path $obs "core\$plugin\data") (Join-Path $libobs "data\obs-plugins\$plugin") -Recurse
    }
    Get-ChildItem $libobs -Recurse -Filter '*.pdb' | Remove-Item

    Expand-WithSevenZip (Join-Path $work 'obs-src.tar.gz') $work
    Expand-WithSevenZip (Join-Path $work 'obs-src.tar') $work @("obs-studio-$obsVersion-sources\libobs")
    $source = Join-Path $work "obs-studio-$obsVersion-sources\libobs"
    robocopy $source (Join-Path $libobs 'include') *.h *.hpp /S /NFL /NDL /NJH /NJS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
    if (-not (Test-Path (Join-Path $libobs 'include\obs.h'))) { throw 'libobs headers are missing.' }
    @"
#pragma once
#define OBS_VERSION "$obsVersion"
#define OBS_VERSION_CANONICAL "$obsVersion"
#define OBS_DATA_PATH "data"
#define OBS_INSTALL_PREFIX ""
#define OBS_PLUGIN_DESTINATION "obs-plugins/64bit"
#define OBS_RELATIVE_PREFIX ""
#define OBS_RELEASE_CANDIDATE 0
#define OBS_BETA 0
"@ | Set-Content -Encoding ascii (Join-Path $libobs 'include\obsconfig.h')
    New-ImportLibrary (Join-Path $libobs 'bin\obs.dll') (Join-Path $libobs 'lib\obs.lib')

    Write-Host 'Preparing libmpv'
    $mpv = Join-Path $work 'mpv'
    $libmpv = Join-Path $Destination 'libmpv'
    Expand-WithSevenZip (Join-Path $work 'mpv.7z') $mpv
    Remove-Item $libmpv -Recurse -Force -ErrorAction SilentlyContinue
    foreach ($dir in 'bin', 'lib') { New-Directory (Join-Path $libmpv $dir) }
    Copy-Item (Join-Path $mpv 'include') $libmpv -Recurse
    Copy-Item (Join-Path $mpv 'libmpv-2.dll') (Join-Path $libmpv 'bin')
    New-ImportLibrary (Join-Path $libmpv 'bin\libmpv-2.dll') (Join-Path $libmpv 'lib\mpv.lib')

    Write-Host 'Preparing ffmpeg'
    $ffmpeg = Join-Path $Destination 'ffmpeg'
    Expand-WithSevenZip (Join-Path $work 'ffmpeg.zip') (Join-Path $work 'ffmpeg')
    Remove-Item $ffmpeg -Recurse -Force -ErrorAction SilentlyContinue
    New-Directory (Join-Path $ffmpeg 'bin')
    foreach ($exe in 'ffmpeg.exe', 'ffprobe.exe') {
        Copy-Item (Join-Path $work "ffmpeg\ffmpeg-9.1-essentials_build\bin\$exe") (Join-Path $ffmpeg 'bin')
    }
    Write-Host "Done: $Destination"
    $global:LASTEXITCODE = 0
} finally {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}
