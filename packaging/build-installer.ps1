param(
    [switch]$SkipTests,
    [switch]$SkipSmokeTest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root 'build\windows-release'
$distDir = Join-Path $root 'dist'
$stageDir = Join-Path $distDir 'stage'
$toolchain = Join-Path $env:USERPROFILE '.local\fragman-toolchain'
$iscc = @(
    (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
    (Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'),
    (Join-Path $env:ProgramFiles 'Inno Setup 6\ISCC.exe')
) | Where-Object { Test-Path $_ } | Select-Object -First 1

function Step($msg) { Write-Host "`n==> $msg" -ForegroundColor Green }

function Stop-Fragman {
    $procs = Get-Process Fragman -ErrorAction SilentlyContinue
    if (-not $procs) { return }
    $procs | ForEach-Object { $_.CloseMainWindow() | Out-Null }
    Start-Sleep -Seconds 3
    Get-Process Fragman -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 500
}

if (-not $iscc) { throw 'Inno Setup 6 not found. Install it with: winget install JRSoftware.InnoSetup --scope user' }

$version = (Select-String -Path (Join-Path $root 'CMakeLists.txt') -Pattern 'project\(Fragman VERSION ([0-9.]+)').Matches[0].Groups[1].Value
Write-Host "Fragman $version"

Step 'Closing running Fragman (exe is locked while it runs)'
Stop-Fragman

Step 'Building (Release)'
if (Test-Path (Join-Path $toolchain 'enter-msvc.ps1')) {
    . (Join-Path $toolchain 'enter-msvc.ps1')
    $env:PATH = (Join-Path $env:LOCALAPPDATA 'Programs\winlibs\mingw64\bin') + ';' + $env:PATH
}
if (-not (Test-Path (Join-Path $buildDir 'CMakeCache.txt'))) {
    cmake -S $root --preset windows-vcpkg-release
    if ($LASTEXITCODE -ne 0) { throw 'Configure failed.' }
}
cmake --build $buildDir
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

if (-not $SkipTests) {
    Step 'Running tests'
    ctest --test-dir $buildDir --output-on-failure --no-tests=error
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
}

Step 'Staging release files'
if (Test-Path $stageDir) { Remove-Item -Recurse -Force $stageDir }
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
$excludeDirs = @('CMakeFiles', 'Testing', 'meta_types', 'qmltypes', 'i18n', 'win-capture', 'vcpkg_installed', '.qt', '.rcc') |
    ForEach-Object { Join-Path $buildDir $_ }
$excludeDirs += Get-ChildItem $buildDir -Directory -Filter '*_autogen' | ForEach-Object FullName
$excludeFiles = @('*.lib', '*.exp', '*.pdb', '*.ilk', '*.obj', '*.cpp', '*.h', '*.cmake', '*.tcl', '*.ninja',
    '.ninja_*', 'CMakeCache.txt', '*.rc', '*.res', 'vcpkg-manifest-install.log', 'test_*.exe', 'make_update.exe', 'Qt6Test.dll', 'i18n.qm', '*.qrc')
robocopy $buildDir $stageDir /E /NFL /NDL /NJH /NJS /NP /XD @excludeDirs /XF @excludeFiles | Out-Null
if ($LASTEXITCODE -ge 8) { throw "robocopy failed ($LASTEXITCODE)" }
Remove-Item -Recurse -Force (Join-Path $stageDir 'qml\Fragman') -ErrorAction SilentlyContinue

Copy-Item (Join-Path $root 'LICENSE') (Join-Path $stageDir 'LICENSE.txt')
Copy-Item (Join-Path $root 'THIRD_PARTY_NOTICES.md') $stageDir

foreach ($dll in 'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll') {
    Copy-Item (Join-Path $env:WINDIR "System32\$dll") $stageDir -Force
}
foreach ($required in 'Fragman.exe', 'ClipStudio.exe', 'obs.dll', 'libmpv-2.dll', 'ffmpeg\bin\ffmpeg.exe', 'platforms\qwindows.dll',
        'tls\qschannelbackend.dll', 'obs-ffmpeg-mux.exe', 'data\obs-plugins\win-capture\graphics-hook64.dll',
        'data\obs-plugins\win-capture\get-graphics-offsets64.exe', 'data\libobs\default.effect', 'obs-plugins\64bit\obs-x264.dll') {
    if (-not (Test-Path (Join-Path $stageDir $required))) { throw "Staged bundle is missing $required" }
}
$stageSize = (Get-ChildItem $stageDir -Recurse -File | Measure-Object Length -Sum).Sum / 1MB
Write-Host ("  staged {0:N0} MB" -f $stageSize)

if (-not $SkipSmokeTest) {
    Step 'Smoke test: launching the staged build'
    $p = Start-Process -FilePath (Join-Path $stageDir 'Fragman.exe') -ArgumentList '--show' -WorkingDirectory $stageDir -PassThru
    $deadline = (Get-Date).AddSeconds(45)
    do { Start-Sleep -Seconds 1; $p.Refresh() } while (-not $p.HasExited -and $p.MainWindowHandle -eq 0 -and (Get-Date) -lt $deadline)
    $p.Refresh()
    if ($p.HasExited) { throw "Staged Fragman exited early (code $($p.ExitCode)) - a runtime file is probably missing." }
    if ($p.MainWindowHandle -eq 0) { Stop-Fragman; throw 'Staged Fragman is running but opened no window (QML failed to load?).' }
    Write-Host "  window up: '$($p.MainWindowTitle)'"
    Stop-Fragman
}

Step 'Packing the update'
$updatePack = Join-Path $distDir 'update-windows-x64.pack'
& (Join-Path $buildDir 'make_update.exe') $stageDir $version $updatePack (Join-Path $distDir 'update-windows-x64.json')
if ($LASTEXITCODE -ne 0) { throw 'make_update failed.' }

Step 'Compiling installer'
& $iscc /Q "/DAppVersion=$version" "/DStageDir=$stageDir" (Join-Path $PSScriptRoot 'Fragman.iss')
if ($LASTEXITCODE -ne 0) { throw 'ISCC failed.' }

$setup = Join-Path $distDir "Fragman-Setup-$version.exe"
Write-Host ("`nDone: {0} ({1:N0} MB)" -f $setup, ((Get-Item $setup).Length / 1MB)) -ForegroundColor Green
