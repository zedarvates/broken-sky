param(
    [Parameter(Mandatory = $true)][string]$Test,
    [string]$Map = '/Game/BrokenSky/Maps/L_Dev',
    [int]$Width = 1280,
    [int]$Height = 720,
    [int]$TimeoutSeconds = 240,
    [int]$MaxFps = 0,
    [switch]$Sound,
    [switch]$LoadingThread,
    [switch]$Person,
    [string]$WindowPictures = '',
    [int]$WindowSeconds = 200,
    [string]$Engine = $env:BROKEN_SKY_ENGINE,
    [string[]]$Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$project = Join-Path $root 'BrokenSky.uproject'
$testPath = if ([IO.Path]::IsPathRooted($Test)) { $Test } else { Join-Path $root $Test }
if (-not (Test-Path $testPath)) { throw "No test script at $testPath" }
$headLine = 0
foreach ($line in @(Get-Content $testPath -TotalCount 60)) {
    $headLine++
    if ($line -notmatch '^#!') { continue }
    if ($line -match '^#!\s*-Person\s*$') { $Person = [switch]$true }
    elseif ($line -match '^#!\s*-Extra\s+(-\S+)\s*$') { if ($Extra -notcontains $Matches[1]) { $Extra += $Matches[1] } }
    else { throw "$testPath, line ${headLine}: '$line' is neither '#! -Person' nor '#! -Extra -<switch>'. The test is not started." }
}
$slots = @($Extra | Where-Object { $_ -like '-BSSaveSlot=*' } | Sort-Object -Unique)
if ($slots.Count -gt 1) { throw "$testPath is given two save slots ($($slots -join ', ')). The test is not started." }
if ($Person -and ($slots.Count -ne 1 -or $slots[0] -notlike '-BSSaveSlot=Test*')) {
    throw "$testPath is started as a person and has no save slot of its own (-BSSaveSlot=Test_...): it would play on the player's saved hero. The test is not started."
}
$logName = 'game-test-' + [IO.Path]::GetFileNameWithoutExtension($testPath) + '.log'
$log = Join-Path $root ('Saved\Logs\' + $logName)
New-Item -ItemType Directory -Force (Split-Path $log), (Join-Path $root 'Saved\Tests') | Out-Null
Remove-Item $log -ErrorAction SilentlyContinue
$started = Get-Date

# Standalone -game has no editor widget registry or texture authoring tools. Leave editor sessions unchanged.
$arguments = @("`"$project`"", $Map, '-game', '-ini:Engine:[ConsoleVariables]:TEDS.Enable=0', '-DisablePlugins=AllToolsets,TextureGraphToolset,TextureGraph', '-windowed', "-ResX=$Width", "-ResY=$Height",
    '-nosplash', '-unattended',
    "-BSTest=`"$testPath`"", "-abslog=`"$log`"")
if ($Person) { $arguments = @($arguments | Where-Object { $_ -ne '-unattended' -and $_ -notlike '-BSTest=*' }) }
$arguments += @('-Multiprocess', '-MultiprocessSaveConfig')
if (-not $Sound) { $arguments += '-nosound' }
if (-not $LoadingThread -and -not $Person) { $arguments += '-NoLoadingScreen' }
$exec = @()
if ($MaxFps -gt 0) { $exec += "t.MaxFPS $MaxFps" }
if ($Person) { $exec += "BSTest $($testPath.Replace([char]92, [char]47))" }
foreach ($item in $Extra) {
    if ($item -match '^-ExecCmds="?(.*?)"?$') { $exec += $Matches[1] } else { $arguments += $item }
}
if ($exec.Count -gt 0) { $arguments += "-ExecCmds=`"$($exec -join ',')`"" }
$process = Start-Process -FilePath (Join-Path $Engine 'Engine\Binaries\Win64\UnrealEditor.exe') -ArgumentList $arguments -PassThru
if ($WindowPictures) {
    $grabOut = if ([IO.Path]::IsPathRooted($WindowPictures)) { $WindowPictures } else { Join-Path $root $WindowPictures }
    New-Item -ItemType Directory -Force $grabOut | Out-Null
    $grabCommand = "& '$(Join-Path $PSScriptRoot 'UI/grab_window.ps1')' -ProcessId $($process.Id) -Out '$grabOut' -Prefix '$([IO.Path]::GetFileNameWithoutExtension($testPath))' -Seconds $WindowSeconds *> '$(Join-Path $grabOut 'grab.log')'"
    $grab = Start-Process pwsh -ArgumentList @('-NoProfile', '-Command', "`"$grabCommand`"") -WindowStyle Hidden -PassThru
}
$quitByItself = $process.WaitForExit($TimeoutSeconds * 1000)
if (-not $quitByItself) { $process | Stop-Process -Force }
if ($grab -and -not $grab.WaitForExit(15000)) { $grab | Stop-Process -Force }

$lines = if (Test-Path $log) { Get-Content $log } else { @() }
if (Test-Path $log) { Copy-Item $log (Join-Path $root 'Saved\Logs\game-test.log') -Force -ErrorAction SilentlyContinue }
$ours = $lines | Where-Object { $_ -match 'LogBrokenSky' } | ForEach-Object { $_ -replace '^\[[^\]]+\]\[[^\]]+\]', '' }
$errors = @($lines | Where-Object { ($_ -match 'Error:' -and $_ -notmatch 'LogBrokenSky: Display') -or $_ -match "Couldn't spawn Pawn|SpawnActor failed because of collision at the spawn location .* for \[BSHeroCharacter\]" })
$shots = @(Get-ChildItem (Join-Path $root 'Saved\Tests') -Filter *.png -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -ge $started })

$wantsQuit = [bool](Select-String -Path $testPath -Pattern '^\s*[0-9.]+\s+quit\s*$' -Quiet)
$reachedEnd = -not $wantsQuit -or [bool]($lines | Where-Object { $_ -match 'BSTest [0-9.]+: quit' } | Select-Object -First 1)

$ours
"---"
"quit by itself: $quitByItself   script ran to its end: $reachedEnd   seconds: $([math]::Round(((Get-Date) - $started).TotalSeconds))   error lines: $($errors.Count)   pictures: $($shots.Count)"
$errors | Select-Object -First 10 | ForEach-Object { $_.Substring(0, [Math]::Min(220, $_.Length)) }
$shots | ForEach-Object { $_.FullName }
if (-not $quitByItself -or -not $reachedEnd -or $errors.Count -gt 0) { exit 1 }
