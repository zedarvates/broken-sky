<#
.SYNOPSIS
Convert L_Zone.umap to Unreal Engine 5.9 World Partition (+ optional HLOD build) for Mission M10.

.DESCRIPTION
By default runs with -ConversionSuffix so the original monolithic L_Zone.umap (269 MB) is preserved
untouched and a side-by-side World Partition map (L_Zone_WP) is produced for benchmarking & visual review.
Pass -InPlace only after validating L_Zone_WP and taking a backup of L_Zone.umap.

.EXAMPLE
$env:BROKEN_SKY_ENGINE = 'C:\Program Files\Epic Games\UE_5.9'
pwsh -File game/Tools/World/convert_l_zone_wp.ps1
pwsh -File game/Tools/World/convert_l_zone_wp.ps1 -BuildHLOD
#>
[CmdletBinding()]
param(
    [string]$Map = '/Game/BrokenSky/Maps/L_Zone',
    [switch]$InPlace,
    [switch]$BuildHLOD,
    [int]$GridSize = 12800,
    [int]$LoadingRange = 25600
)

$ErrorActionPreference = 'Stop'
$Engine = $env:BROKEN_SKY_ENGINE
if (-not $Engine) {
    throw 'Set BROKEN_SKY_ENGINE to the folder containing Engine (e.g. C:\Program Files\Epic Games\UE_5.9).'
}

$EditorCmd = Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor-Cmd.exe'
if (-not (Test-Path $EditorCmd)) {
    throw "UnrealEditor-Cmd.exe not found at $EditorCmd"
}

$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
$Project = Join-Path $RepoRoot 'game\BrokenSky.uproject'
$SourceUmap = Join-Path $RepoRoot 'game\Content\BrokenSky\Maps\L_Zone.umap'
$LogDir = Join-Path $RepoRoot 'game\Saved\Logs\WorldPartition'
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null

if (Test-Path $SourceUmap) {
    $SizeMB = [math]::Round((Get-Item $SourceUmap).Length / 1MB, 1)
    Write-Host "Source map: $SourceUmap ($SizeMB MB)"
}

$ConvertLog = Join-Path $LogDir 'wp_convert.log'
$ConvertArgs = @(
    $Project,
    '-run=WorldPartitionConvertCommandlet',
    $Map,
    '-AllowCommandletRendering',
    '-SkipStableGUIDValidation',
    "-RuntimeGridSize=$GridSize",
    "-RuntimeLoadingRange=$LoadingRange",
    '-unattended',
    '-nop4',
    '-nosplash',
    "-abslog=$ConvertLog"
)
if (-not $InPlace) {
    $ConvertArgs += '-ConversionSuffix'
    Write-Host 'Mode: side-by-side (-ConversionSuffix -> L_Zone_WP). Original L_Zone.umap stays untouched.'
} else {
    Write-Warning 'Mode: IN-PLACE conversion! Make sure you backed up L_Zone.umap first.'
}

Write-Host "Running WorldPartitionConvertCommandlet (log: $ConvertLog)..."
& $EditorCmd @ConvertArgs
if ($LASTEXITCODE -ne 0) {
    throw "WorldPartitionConvertCommandlet failed with exit code $LASTEXITCODE. Inspect $ConvertLog"
}

$TargetMap = if ($InPlace) { $Map } else { "${Map}_WP" }
Write-Host "World Partition conversion succeeded: $TargetMap"

if ($BuildHLOD) {
    $HlodLog = Join-Path $LogDir 'wp_hlod.log'
    $HlodArgs = @(
        $Project,
        '-run=WorldPartitionBuilderCommandlet',
        $TargetMap,
        '-Builder=WorldPartitionHLODsBuilder',
        '-SetupHLODs',
        '-BuildHLODs',
        '-AllowCommandletRendering',
        '-unattended',
        '-nop4',
        '-nosplash',
        "-abslog=$HlodLog"
    )
    Write-Host "Running WorldPartitionHLODsBuilder (log: $HlodLog)..."
    & $EditorCmd @HlodArgs
    if ($LASTEXITCODE -ne 0) {
        throw "WorldPartitionHLODsBuilder failed with exit code $LASTEXITCODE. Inspect $HlodLog"
    }
    Write-Host "HLOD build succeeded for $TargetMap"
}

$MapsDir = Join-Path $RepoRoot 'game\Content\BrokenSky\Maps'
Get-ChildItem $MapsDir -Filter 'L_Zone*' | Select-Object Name, @{Name='SizeMB';Expression={[math]::Round($_.Length/1MB, 2)}}, LastWriteTime | Format-Table -AutoSize
