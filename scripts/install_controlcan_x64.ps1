param(
    [string]$Archive = (Join-Path (Split-Path -Parent $PSScriptRoot) 'ControlCAN_demo.zip')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$archivePath = [System.IO.Path]::GetFullPath($Archive)
if (-not (Test-Path -LiteralPath $archivePath -PathType Leaf)) {
    throw "Cannot find ControlCAN_demo.zip: $archivePath"
}
$temp = Join-Path $env:TEMP ("bms-controlcan-" + [guid]::NewGuid().ToString("N"))
try {
    Expand-Archive -LiteralPath $archivePath -DestinationPath $temp -Force
    $dll = Get-ChildItem -LiteralPath $temp -Recurse -File -Filter 'ControlCAN.dll' |
        Where-Object { $_.Directory.Name -eq 'ControlCANx64' } |
        Select-Object -First 1
    if ($null -eq $dll) {
        throw "ControlCANx64/ControlCAN.dll was not found in the archive."
    }
    $source = $dll.Directory.FullName
    $destination = Join-Path $root 'libs/ControlCANx64'
    $kernelDestination = Join-Path $destination 'kerneldlls'
    New-Item -ItemType Directory -Force -Path $kernelDestination | Out-Null
    Copy-Item -LiteralPath $dll.FullName -Destination (Join-Path $destination 'ControlCAN.dll') -Force
    if (-not (Test-Path -LiteralPath (Join-Path $source 'kerneldlls/USBCAN.dll'))) {
        throw 'ControlCANx64/kerneldlls/USBCAN.dll is missing from the archive.'
    }
    Get-ChildItem -LiteralPath (Join-Path $source 'kerneldlls') -File |
        Copy-Item -Destination $kernelDestination -Force
    Write-Host "Installed vendor x64 ControlCAN runtime to $destination"
    Write-Host 'Rerun qmake and rebuild in Qt Creator to copy the SDK DLLs into output.'
} finally {
    if (Test-Path -LiteralPath $temp) {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}
