& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    $base = 'https://github.com/Crystalled/clipfarming/releases/latest/download'
    $name = 'ClipStudio-Setup.exe'
    $setup = Join-Path $env:TEMP $name
    $sums = Join-Path $env:TEMP 'ClipStudio-SHA256SUMS'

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
