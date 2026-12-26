& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    if (-not [Environment]::Is64BitOperatingSystem -or [Environment]::OSVersion.Version.Major -lt 10) {
        throw 'Fragman requires 64-bit Windows 10 or later.'
    }

    $base = 'https://github.com/Crystalled/Fragman/releases/latest/download'
    $name = 'Fragman-Setup.exe'
    $setup = Join-Path $env:TEMP $name
    $sums = Join-Path $env:TEMP 'Fragman-SHA256SUMS'

    try {
        Write-Host "Downloading $name..."
        Invoke-WebRequest "$base/$name" -OutFile $setup -UseBasicParsing
        Invoke-WebRequest "$base/SHA256SUMS" -OutFile $sums -UseBasicParsing

        $line = Get-Content $sums | Where-Object { $_ -match "\s$([regex]::Escape($name))$" }
        $expected = ("$line" -split '\s+')[0]
        if (-not $expected -or (Get-FileHash $setup -Algorithm SHA256).Hash -ne $expected) {
            throw "Checksum mismatch: $name"
        }
        Start-Process $setup -Wait
    } finally {
        Remove-Item $setup, $sums -ErrorAction SilentlyContinue
    }
}
