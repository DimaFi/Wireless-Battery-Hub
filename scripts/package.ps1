param([string]$BuildDirectory = "build")

$ErrorActionPreference = "Stop"
$repository = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $repository
try {
    $build = (Resolve-Path -LiteralPath $BuildDirectory).Path
    $changes = @(git status --porcelain)
    if ($LASTEXITCODE -ne 0) { throw "Git could not read the source revision." }
    if ($changes.Count -gt 0) { throw "Commit the source changes, then rebuild and package that revision." }
    $stage = Join-Path $build "portable"
    cmake --install $build --config Release --prefix $stage
    if ($LASTEXITCODE -ne 0) { throw "Could not stage portable files." }
    git archive --format=zip --prefix=WirelessBatteryHub-source/ "--output=$stage/source.zip" HEAD
    if ($LASTEXITCODE -ne 0) { throw "Could not archive the corresponding source." }
    $paths = @("WirelessBatteryHub.exe", "README.md", "LICENSE", "NOTICE.md", "portable.ini", "docs", "source.zip") |
        ForEach-Object { Join-Path $stage $_ }
    $archive = Join-Path $build "WirelessBatteryHub-portable-x64.zip"
    Compress-Archive -LiteralPath $paths -DestinationPath $archive -Force
    Get-Item -LiteralPath $archive | Select-Object Name, Length
}
finally {
    Pop-Location
}
