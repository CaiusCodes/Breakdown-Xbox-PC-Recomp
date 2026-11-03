# Breakdown area sweep: one background test run per area, one after another (docs/testing.md).
# Each run starts a new game in the area, looks around and walks a few steps (tests\look_around.txt), in a small
# window in the screen's corner that never takes the focus, with no sound and no input from your keyboard, mouse or
# controllers. Pictures and a result per area go to resources\tests\sweep-<date>-<time>\<area> beside Breakdown.exe.
#
#   powershell -ExecutionPolicy Bypass -File tests\sweep.ps1                     every area
#   powershell -ExecutionPolicy Bypass -File tests\sweep.ps1 -Areas bettou,plant  some
#   ... -Gpu low-power                                                            on the integrated graphics
param(
    [string]$Exe = (Join-Path $PSScriptRoot "..\out\build\release\Breakdown.exe"),
    [string[]]$Areas = @("hon_under", "bettou", "hon_hon", "plant", "labo1", "labo2", "shaft", "kyodo1", "gesui",
                         "tunnel2", "park", "hill", "silo", "future", "future2", "park2", "hill2", "silo2", "axis",
                         "park3", "ending"),
    [string]$Test = (Join-Path $PSScriptRoot "look_around.txt"),
    [string]$Gpu = ""
)
$ErrorActionPreference = "Stop"
# -File hands "-Areas a,b" over as one string: split it
$Areas = @($Areas | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$Exe = (Resolve-Path $Exe).Path
$Test = (Resolve-Path $Test).Path
$res = Join-Path (Split-Path $Exe) "resources"
$base = if (Test-Path $res) { $res } else { Split-Path $Exe }
$root = Join-Path $base ("tests\sweep-" + (Get-Date -Format "yyyyMMdd-HHmmss"))
New-Item -ItemType Directory -Force -Path $root | Out-Null
Write-Host "Sweep of $($Areas.Count) areas into $root"
$summary = @()
foreach ($a in $Areas) {
    $out = Join-Path $root $a
    $argList = @("--test", "`"$Test`"", "--test-set", "area=$a", "--test-set", "`"out=$out`"")
    if ($Gpu) { $argList += @("--test-set", "gpu=$Gpu") }
    $start = Get-Date
    Write-Host -NoNewline ("{0,-10} " -f $a)
    $p = Start-Process -FilePath $Exe -ArgumentList $argList -PassThru -Wait
    $result = Join-Path $out "result.txt"
    $ended = if (Test-Path $result) { ((Get-Content $result) | Where-Object { $_ -like "ended *" }) -replace "^ended ", "" } else { "no result (exit code $($p.ExitCode))" }
    $pictures = @(Get-ChildItem -Path (Join-Path $out "pictures") -Filter *.png -ErrorAction SilentlyContinue).Count
    $secs = [int]((Get-Date) - $start).TotalSeconds
    Write-Host ("{0}, {1} pictures, {2} s" -f $ended, $pictures, $secs)
    $summary += "{0,-10} {1}, {2} pictures, {3} s" -f $a, $ended, $pictures, $secs
}
$summary | Set-Content (Join-Path $root "summary.txt")
Write-Host "Done: $root\summary.txt"
