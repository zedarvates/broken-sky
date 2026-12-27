# Local dedicated realm. Use a fresh run directory. Create stop.txt there to drain and stop.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$RunDir,
    [Parameter(Mandatory)][string]$RealmFile,
    [string]$Engine = $env:BROKEN_SKY_ENGINE,
    [string]$Project = (Join-Path (Split-Path $PSScriptRoot) 'BrokenSky.uproject'),
    [ValidateRange(1,65535)][int]$Port = 7777,
    [ValidateRange(1,65535)][int]$AccountsPort = 7700,
    [switch]$TestMode
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath "$Engine/Engine/Binaries/Win64/UnrealEditor.exe").Path
$Project = (Resolve-Path -LiteralPath $Project).Path
$RealmFile = (Resolve-Path -LiteralPath $RealmFile).Path
$RunDir = (New-Item -ItemType Directory -Path $RunDir).FullName
$stop = Join-Path $RunDir 'stop.txt'
$generation = 0
while (!(Test-Path -LiteralPath $stop)) {
    if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP $Port busy" }
    $generation++
    $log = Join-Path $RunDir "server$generation.log"
    $signal = Join-Path $RunDir "restart-$([guid]::NewGuid()).txt"
    $options = @('"' + $Project + '"') + @('/Game/BrokenSky/Maps/L_Zone','-server','-nullrhi',
        '-unattended','-nosound','-multiprocess','-multiprocesssaveconfig','-multihome=127.0.0.1',
        "-port=$Port","-BSAccountsPort=$AccountsPort",('-BSRealmFile="' + $RealmFile + '"'),
        ('-BSRealmStopFile="' + $stop + '"'),('-BSRealmRestartFile="' + $signal + '"'),('-abslog="' + $log + '"'))
    if ($TestMode) { $options += @('-BSNetTests','-ini:Game:[/Script/BrokenSky.BSAIPlayerSettings]:bOnServer=False') }
    if (Test-Path -LiteralPath $stop) { break }
    $realm = Start-Process -FilePath $exe -ArgumentList $options -PassThru -WindowStyle Hidden
    "$(Get-Date -Format o) generation=$generation pid=$($realm.Id)" | Add-Content "$RunDir/supervisor.log"
    $realm.WaitForExit()
    "$(Get-Date -Format o) exit=$($realm.ExitCode)" | Add-Content "$RunDir/supervisor.log"
    if ($realm.ExitCode -ne 0 -or !(Select-String -Quiet -LiteralPath $log -SimpleMatch 'Realm: this server ends; every hero is written')) {
        throw 'Realm failed to drain cleanly. Automatic restart disabled.'
    }
    if (!(Test-Path -LiteralPath $signal) -or (Get-Content -Raw -LiteralPath $signal) -cne 'restart') { break }
}
