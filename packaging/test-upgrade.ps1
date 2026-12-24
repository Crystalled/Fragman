# Installs an older release, runs the new setup over it and checks the result.
# Changes the installed programs, so it only runs on CI.
param(
    [Parameter(Mandatory)][string]$OldSetup,
    [Parameter(Mandatory)][string]$NewSetup,
    [Parameter(Mandatory)][string]$Version
)

$ErrorActionPreference = 'Stop'
if (-not $env:CI) { throw 'This script is meant for CI.' }

$silent = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART'
$key = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{6F1C2B8E-4E7A-4C55-9D1E-3A2B7C9E5F41}_is1'
# Releases up to 0.1.4 were called ClipStudio. An update stays in the folder it finds.
$oldUserDir = Join-Path $env:LOCALAPPDATA 'Programs\ClipStudio'
$newUserDir = Join-Path $env:LOCALAPPDATA 'Programs\Fragman'
$allUsersDir = Join-Path $env:ProgramFiles 'ClipStudio'
$settings = Join-Path $env:LOCALAPPDATA 'ClipStudio\ClipStudio\config.json'
$menu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'

function Invoke-Setup($file, $arguments) {
    $p = Start-Process $file $arguments -PassThru
    if (-not $p.WaitForExit(300000)) { $p.Kill(); throw "$file did not finish" }
    if ($p.ExitCode -ne 0) { throw "$file failed with code $($p.ExitCode)" }
}
function Assert($condition, $message) { if (-not $condition) { throw "Failed: $message" }; Write-Host "  ok: $message" }

New-Item -ItemType Directory -Force (Split-Path $settings) | Out-Null
Set-Content $settings '{"general":{"language":"tr_TR"}}'

foreach ($case in @(
        @{ Mode = '/CURRENTUSER'; Dir = $oldUserDir; Result = $oldUserDir; Root = 'HKCU:' },
        @{ Mode = '/ALLUSERS'; Dir = $allUsersDir; Result = $newUserDir; Root = 'HKLM:' })) {
    Write-Host "Upgrade from $($case.Mode)"
    $userDir = $case.Result
    Invoke-Setup $OldSetup "$silent $($case.Mode)"
    Assert (Test-Path (Join-Path $case.Dir 'ClipStudio.exe')) 'old version installed'
    Assert (Test-Path "$($case.Root)\$key") 'old version registered'

    # Upgrading while the app is open is the common case.
    $app = Start-Process (Join-Path $case.Dir 'ClipStudio.exe') '--minimized' -PassThru
    Start-Sleep -Seconds 5
    Invoke-Setup $NewSetup $silent

    Assert $app.HasExited 'running app was closed'
    $exe = Get-Item (Join-Path $userDir 'Fragman.exe')
    Assert ($exe.VersionInfo.ProductVersion -like "$Version*") "exe is $Version"
    Assert ((Get-ItemProperty "HKCU:\$key").DisplayVersion -eq $Version) "registered as $Version"
    Assert (-not (Test-Path "HKLM:\$key")) 'no all-users registration left'
    Assert (-not (Test-Path (Join-Path $allUsersDir 'ClipStudio.exe'))) 'no all-users copy left'
    Assert (Test-Path "$menu\Fragman\Fragman.lnk") 'new shortcut'
    Assert (-not (Test-Path "$menu\ClipStudio")) 'old shortcut removed'
    Assert ((Get-Content $settings -Raw) -match 'tr_TR') 'settings kept'

    foreach ($line in Get-Content (Join-Path $userDir 'files.txt')) {
        if (-not (Test-Path (Join-Path $userDir $line))) { throw "Missing after upgrade: $line" }
    }
    Write-Host '  ok: all files present'

    Invoke-Setup (Join-Path $userDir 'unins000.exe') $silent
    $deadline = (Get-Date).AddSeconds(60)
    while ((Test-Path $userDir) -and (Get-Date) -lt $deadline) { Start-Sleep -Seconds 1 }
    Assert (-not (Test-Path $userDir)) 'uninstall leaves nothing behind'
    Assert (Test-Path $settings) 'uninstall keeps settings'
}
