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
$dir = Join-Path $env:LOCALAPPDATA 'Programs\Fragman'
$settings = Join-Path $env:LOCALAPPDATA 'Fragman\Fragman\config.json'
$menu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'

function Invoke-Setup($file, $arguments) {
    $p = Start-Process $file $arguments -PassThru
    if (-not $p.WaitForExit(300000)) { $p.Kill(); throw "$file did not finish" }
    if ($p.ExitCode -ne 0) { throw "$file failed with code $($p.ExitCode)" }
}
function Assert($condition, $message) { if (-not $condition) { throw "Failed: $message" }; Write-Host "  ok: $message" }

New-Item -ItemType Directory -Force (Split-Path $settings) | Out-Null
Set-Content $settings '{"general":{"language":"tr_TR"}}'

Invoke-Setup $OldSetup $silent
$exe = Join-Path $dir 'Fragman.exe'
Assert (Test-Path $exe) 'old version installed'
Assert (Test-Path "HKCU:\$key") 'old version registered'

# Upgrading while the app is open is the common case.
$app = Start-Process $exe '--minimized' -PassThru
Start-Sleep -Seconds 5
Invoke-Setup $NewSetup $silent

Assert $app.HasExited 'running app was closed'
Assert ((Get-Item $exe).VersionInfo.ProductVersion -like "$Version*") "exe is $Version"
Assert ((Get-ItemProperty "HKCU:\$key").DisplayVersion -eq $Version) "registered as $Version"
Assert (Test-Path "$menu\Fragman\Fragman.lnk") 'shortcut'
Assert ((Get-Content $settings -Raw) -match 'tr_TR') 'settings kept'

foreach ($line in Get-Content (Join-Path $dir 'files.txt')) {
    if (-not (Test-Path (Join-Path $dir $line))) { throw "Missing after upgrade: $line" }
}
Write-Host '  ok: all files present'

$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
Set-ItemProperty $run 'Fragman' "`"$exe`" --minimized"
$task = 'ClipStudioElevatedAutostart'
Register-ScheduledTask $task -Action (New-ScheduledTaskAction -Execute $exe) | Out-Null
$config = Get-Content $settings -Raw | ConvertFrom-Json
$config.general | Add-Member runAsAdmin $true -Force
[IO.File]::WriteAllText($settings, (($config | ConvertTo-Json -Depth 20) -replace '":\s+', '": '))
$app = Start-Process $exe '--minimized' -PassThru
Start-Sleep -Seconds 5
Assert ((Get-Content $settings -Raw) -match '"runAsAdmin": true') 'the app keeps the administrator setting'
Invoke-Setup (Join-Path $dir 'unins000.exe') $silent
$deadline = (Get-Date).AddSeconds(60)
while ((Test-Path $dir) -and (Get-Date) -lt $deadline) { Start-Sleep -Seconds 1 }
Assert (-not (Test-Path $dir)) 'uninstall leaves nothing behind'
Assert $app.HasExited 'uninstall closes the app'
Assert (-not (Get-ItemProperty $run).PSObject.Properties['Fragman']) 'uninstall removes the startup entry'
Assert (-not (Get-ScheduledTask $task -ErrorAction SilentlyContinue)) 'uninstall removes the logon task'
$config = Get-Content $settings -Raw | ConvertFrom-Json
Assert ($config.general.language -eq 'tr_TR') 'uninstall keeps settings'
Assert ($config.general.runAsAdmin -eq $false) 'the administrator setting is off after uninstalling'
