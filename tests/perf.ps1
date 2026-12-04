# Breakdown performance runs: tests\perf.txt once per area in the background test mode (docs/testing.md), with
# XBE_PERF=1, and a summary of the last seconds of play (the area is up and the hero turns and walks):
# - the renderer's host time a frame and the title thread's work a frame, from the log's perf lines
# - the process's CPU use (cores busy) and its busiest threads by name, sampled while it runs
#
#   powershell -ExecutionPolicy Bypass -File tests\perf.ps1 -Name base                      the default areas
#   powershell -ExecutionPolicy Bypass -File tests\perf.ps1 -Name base -Areas plant -Repeat 3
#   ... -Set "render_scale=3","frame_rate=3"                                                 more --test-set options
# Output: <Out>\<Name>\<area>-<n>\ (the run) and <Out>\<Name>\summary.txt.
param(
    [string]$Name = ("perf-" + (Get-Date -Format "yyyyMMdd-HHmmss")),
    [string]$Exe = (Join-Path $PSScriptRoot "..\out\build\release\Breakdown.exe"),
    [string[]]$Areas = @("hon_under", "bettou", "plant", "gesui", "silo2", "park2"),
    [string]$Test = (Join-Path $PSScriptRoot "perf.txt"),
    [string[]]$Set = @(),
    [int]$Repeat = 1,
    [int]$Window = 34,        # seconds of play summed up, ending a second before the run's end
    [string]$Out = ""
)
$ErrorActionPreference = "Stop"
$Areas = @($Areas | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$Set = @($Set | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ })
$Exe = (Resolve-Path $Exe).Path
$Test = (Resolve-Path $Test).Path
if (-not $Out) {
    $res = Join-Path (Split-Path $Exe) "resources"
    $base = if (Test-Path $res) { $res } else { Split-Path $Exe }
    $Out = Join-Path $base "tests"
}
$root = Join-Path $Out $Name
New-Item -ItemType Directory -Force -Path $root | Out-Null

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class BdThreadName {
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint id);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll")] static extern int GetThreadDescription(IntPtr h, out IntPtr desc);
    [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr p);
    public static string Get(int id) {
        IntPtr h = OpenThread(0x1000, false, (uint)id);  // THREAD_QUERY_LIMITED_INFORMATION
        if (h == IntPtr.Zero) return "";
        string s = "";
        IntPtr d;
        if (GetThreadDescription(h, out d) >= 0 && d != IntPtr.Zero) { s = Marshal.PtrToStringUni(d); LocalFree(d); }
        CloseHandle(h);
        return s;
    }
}
"@

function Snapshot($p) {
    $p.Refresh()
    $t = @{}
    foreach ($th in $p.Threads) {
        try { $t[$th.Id] = $th.TotalProcessorTime.TotalSeconds } catch {}
    }
    [pscustomobject]@{ Wall = (Get-Date); Cpu = $p.TotalProcessorTime.TotalSeconds; Threads = $t }
}

function Median($xs) {
    $s = @($xs | Sort-Object)
    if ($s.Count -eq 0) { return [double]::NaN }
    $s[[int][Math]::Floor(($s.Count - 1) / 2)]
}

$summary = @("perf runs '$Name': $Exe", "test $Test, options: $($Set -join ' ')", "window: the last $Window s of each run (in play)", "")
$env:XBE_PERF = "1"
foreach ($a in $Areas) {
    for ($r = 1; $r -le $Repeat; $r++) {
        $out = Join-Path $root "$a-$r"
        $argList = @("--test", "`"$Test`"", "--test-set", "area=$a", "--test-set", "`"out=$out`"")
        foreach ($s in $Set) { $argList += @("--test-set", $s) }
        $p = Start-Process -FilePath $Exe -ArgumentList $argList -PassThru
        $snaps = New-Object System.Collections.ArrayList
        $names = @{}
        while (-not $p.HasExited) {
            try {
                $snap = Snapshot $p
                [void]$snaps.Add($snap)
                # threads name themselves after they start: ask again until a name comes
                foreach ($id in $snap.Threads.Keys) { if (-not $names[$id]) { $names[$id] = [BdThreadName]::Get($id) } }
            } catch {}
            Start-Sleep -Milliseconds 1000
        }
        $result = Join-Path $out "result.txt"
        $ended = if (Test-Path $result) { ((Get-Content $result) | Where-Object { $_ -like "ended *" }) -replace "^ended ", "" } else { "no result" }
        $line = "{0,-10} #{1}: {2}" -f $a, $r, $ended
        # the window: from the snapshots, the last $Window s before the last sample a second before the end
        if ($snaps.Count -gt $Window + 2) {
            $endS = $snaps[$snaps.Count - 2]
            $startS = $snaps | Where-Object { ($endS.Wall - $_.Wall).TotalSeconds -le $Window } | Select-Object -First 1
            $wall = ($endS.Wall - $startS.Wall).TotalSeconds
            $cores = ($endS.Cpu - $startS.Cpu) / $wall
            $busy = @()
            foreach ($id in $endS.Threads.Keys) {
                $c0 = if ($startS.Threads.ContainsKey($id)) { $startS.Threads[$id] } else { 0 }
                $busy += [pscustomobject]@{ Id = $id; Name = $names[$id]; Cores = ($endS.Threads[$id] - $c0) / $wall }
            }
            $top = ($busy | Sort-Object Cores -Descending | Select-Object -First 6 | ForEach-Object {
                    $n = if ($_.Name) { $_.Name } else { "thread $($_.Id)" }; "{0} {1:N3}" -f $n, $_.Cores }) -join ", "
            $line += (" | CPU {0:N2} cores: {1}" -f $cores, $top)
            # the log's perf lines in the same window (log times are seconds since start; the end is the last line)
            $log = Join-Path $out "breakdown-test.log"
            if (Test-Path $log) {
                $lines = Get-Content $log
                $times = $lines | ForEach-Object { if ($_ -match '^\[\s*([0-9.]+)\]') { [double]$Matches[1] } }
                $tEnd = ($times | Measure-Object -Maximum).Maximum - 1
                $tStart = $tEnd - $Window
                $host_ = @(); $fps = @(); $rec = @(); $draws = @(); $work = @(); $p95 = @(); $max = @(); $over = 0; $long = 0; $low1 = @(); $sd = @(); $hitch = 0; $mem = ''
                foreach ($l in $lines) {
                    if ($l -notmatch '^\[\s*([0-9.]+)\]') { continue }
                    $t = [double]$Matches[1]
                    if ($l -match 'long frame') { if ($t -gt 5) { $long++ } }
                    if ($t -lt $tStart -or $t -gt $tEnd) { continue }
                    if ($l -match 'perf: ([0-9.]+) fps [0-9.]+ ms/frame \| host ([0-9.]+)') { $fps += [double]$Matches[1]; $host_ += [double]$Matches[2] }
                    elseif ($l -match 'perf: per frame ([0-9]+) draws') { $draws += [double]$Matches[1] }
                    elseif ($l -match 'perf: frame times .* 1% low ([0-9.]+) fps.* spread \(sd\) ([0-9.]+) ms, (\d+) over') {
                        $low1 += [double]$Matches[1]; $sd += [double]$Matches[2]; $hitch += [int]$Matches[3] }
                    elseif ($l -match 'perf: memory: (.*)') { $mem = $Matches[1] }
                    elseif ($l -match 'title thread: \d+ frames, work avg ([0-9.]+) ms, p95 ([0-9.]+), max ([0-9.]+), (\d+) over') {
                        $work += [double]$Matches[1]; $p95 += [double]$Matches[2]; $max += [double]$Matches[3]; $over += [int]$Matches[4] }
                }
                $line += (" | fps {0:N1}, renderer host {1:N2} ms (median of {2} s), draws {3:N0}, title work avg {4:N2} p95 {5:N2} max {6:N1} ms, {7} over 16.7, long frames in the run {8} | 1% low {9:N1} fps, frame time sd {10:N2} ms, {11} over 1.5x median | {12}" -f `
                        (Median $fps), (Median $host_), $host_.Count, (Median $draws), (Median $work), (Median $p95), (($max | Measure-Object -Maximum).Maximum), $over, $long, (Median $low1), (Median $sd), $hitch, $mem)
            }
        }
        Write-Host $line
        $summary += $line
    }
}
$summary | Set-Content (Join-Path $root "summary.txt")
Write-Host "Done: $root\summary.txt"
