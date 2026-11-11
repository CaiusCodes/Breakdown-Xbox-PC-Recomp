# Breakdown background test under RenderDoc (docs/testing.md): runs one test file in test mode with RenderDoc injected,
# and RenderDoc captures the frames the test's option renderdoc_capture names (a list: renderdoc_capture 1800,1900).
# The captures (.rdc) go to <out>\rdoc. Open one with out\tools\renderdoc\qrenderdoc.exe, or turn it into XML with
#   out\tools\renderdoc\renderdoccmd.exe convert -f <capture>.rdc -o <capture>.zip.xml
#
#   powershell -ExecutionPolicy Bypass -File tests\renderdoc_capture.ps1 -Test tests\look_around.txt -Out <folder> `
#       -Set "area=bettou","renderdoc_capture=1900"
param(
    [Parameter(Mandatory = $true)][string]$Test,
    [Parameter(Mandatory = $true)][string]$Out,
    [string[]]$Set = @(),
    [string]$Exe = "",
    [string]$RenderDoc = ""
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $Exe) { $Exe = Join-Path $here "..\out\build\release\Breakdown.exe" }
if (-not $RenderDoc) { $RenderDoc = Join-Path $here "..\out\tools\renderdoc\renderdoccmd.exe" }
$Exe = (Resolve-Path $Exe).Path
$Test = (Resolve-Path $Test).Path
if (-not (Test-Path $RenderDoc)) {
    throw "RenderDoc not found at $RenderDoc (the portable zip from renderdoc.org, unpacked to out\tools\renderdoc)"
}
New-Item -ItemType Directory -Force -Path (Join-Path $Out "rdoc") | Out-Null
$Out = (Resolve-Path $Out).Path
$argList = @("capture", "-w", "-d", "`"$(Split-Path $Exe)`"", "-c", "`"$(Join-Path $Out 'rdoc\breakdown')`"", "`"$Exe`"",
             "--test", "`"$Test`"", "--test-set", "`"out=$Out`"")
# -File hands "-Set a=b,c=d" over as one string; a value may itself hold commas (frame lists), so split on "," only
# before a key=
$pairs = @()
foreach ($s in $Set) { $pairs += [regex]::Split($s, ",(?=[A-Za-z_]+=)") | Where-Object { $_ } }
foreach ($p in $pairs) { $argList += @("--test-set", "`"$p`"") }
$proc = Start-Process -FilePath $RenderDoc -ArgumentList $argList -PassThru -Wait -WindowStyle Hidden
$result = Join-Path $Out "result.txt"
if (Test-Path $result) { Get-Content $result | Where-Object { $_ -like "ended *" } }
Get-ChildItem (Join-Path $Out "rdoc") -Filter *.rdc | ForEach-Object { "{0}  {1:N0} MB" -f $_.FullName, ($_.Length / 1MB) }
