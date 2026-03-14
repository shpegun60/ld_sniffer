param(
    [Parameter(Mandatory = $true)]
    [string]$TargetExe,

    [Parameter(Mandatory = $true)]
    [string]$QtBinDir,

    [Parameter(Mandatory = $true)]
    [string]$QtPluginsDir,

    [Parameter(Mandatory = $true)]
    [string]$MingwBinDir
)

$ErrorActionPreference = 'Stop'

$targetExe = [System.IO.Path]::GetFullPath($TargetExe)
$deployDir = Split-Path -Parent $targetExe
$platformsDir = Join-Path $deployDir 'platforms'
$stylesDir = Join-Path $deployDir 'styles'

New-Item -ItemType Directory -Force -Path $platformsDir | Out-Null
New-Item -ItemType Directory -Force -Path $stylesDir | Out-Null

$filesToCopy = @(
    @{ Source = (Join-Path $QtBinDir 'Qt6Core.dll');        Destination = (Join-Path $deployDir 'Qt6Core.dll') }
    @{ Source = (Join-Path $QtBinDir 'Qt6Gui.dll');         Destination = (Join-Path $deployDir 'Qt6Gui.dll') }
    @{ Source = (Join-Path $QtBinDir 'Qt6Widgets.dll');     Destination = (Join-Path $deployDir 'Qt6Widgets.dll') }
    @{ Source = (Join-Path $MingwBinDir 'libgcc_s_seh-1.dll'); Destination = (Join-Path $deployDir 'libgcc_s_seh-1.dll') }
    @{ Source = (Join-Path $MingwBinDir 'libstdc++-6.dll'); Destination = (Join-Path $deployDir 'libstdc++-6.dll') }
    @{ Source = (Join-Path $MingwBinDir 'libwinpthread-1.dll'); Destination = (Join-Path $deployDir 'libwinpthread-1.dll') }
    @{ Source = (Join-Path $QtPluginsDir 'platforms\qwindows.dll'); Destination = (Join-Path $platformsDir 'qwindows.dll') }
    @{ Source = (Join-Path $QtPluginsDir 'styles\qmodernwindowsstyle.dll'); Destination = (Join-Path $stylesDir 'qmodernwindowsstyle.dll') }
    @{ Source = $targetExe; Destination = (Join-Path $deployDir 'arm-none-eabi-ld.exe') }
    @{ Source = $targetExe; Destination = (Join-Path $deployDir 'arm-none-eabi-ld.bfd.exe') }
    @{ Source = $targetExe; Destination = (Join-Path $deployDir 'ld.exe') }
    @{ Source = $targetExe; Destination = (Join-Path $deployDir 'ld.bfd.exe') }
)

foreach ($entry in $filesToCopy) {
    if (-not (Test-Path -LiteralPath $entry.Source)) {
        throw "Missing deploy source: $($entry.Source)"
    }

    Copy-Item -LiteralPath $entry.Source -Destination $entry.Destination -Force
}
