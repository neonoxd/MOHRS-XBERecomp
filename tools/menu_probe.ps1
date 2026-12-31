# A short menu test in its own run folder: MOHRS_MENU_PROBE presses controller buttons inside the game (no keys or
# mouse of the PC's), "capture" saves frames under the folder's captures\. Leaves the player's settings and saves alone.
# Ask before launching while the user is using the PC (HANDOVER.md).
# powershell -NoProfile -File tools/menu_probe.ps1 -Level 1_1 -Script "8:start,10:right,11.5:right,13:capture" -Seconds 16
param(
    [string]$Level = "1_1",
    [string]$Script = "",
    [int]$Seconds = 20,
    [switch]$Coop,
    [ValidateSet("30", "60", "unlocked")][string]$Rate = "60",
    [int]$Cap = 60,
    [int]$Width = 1280,
    [int]$Height = 720,
    [switch]$CopyProfiles,
    [switch]$EventTrace
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
if (Get-Process MOHRS,MOHRSCoop -ErrorAction SilentlyContinue) { throw "Close the running game before this test." }
if ($Seconds -lt 2 -or ($Level -and $Level -notmatch '^\d+_\d+$')) { throw "Invalid probe arguments" }
$tag = "menu_{0}_{1}_{2}" -f $Level, $Rate, (Get-Date -Format 'yyyyMMdd_HHmmss_fff')
$dir = Join-Path $root "re\menu-probes\$tag"
New-Item -ItemType Directory -Path $dir -Force | Out-Null
foreach ($name in 'MOHRS.exe','MOHRS.dll','MOHRSCoop.exe','MOHRSCoop.dll') {
    Copy-Item -LiteralPath (Join-Path $root "out\build\release\$name") -Destination $dir
}
Get-ChildItem -LiteralPath $dir -Filter '*.dll' | ForEach-Object { $_.LastWriteTime = Get-Date }
if ($CopyProfiles) {
    # Copy only the profile/save partition into the isolated run. The player's files are never written back.
    $profiles = Join-Path $root 'out\build\release\hdd\E\UDATA'
    if (!(Test-Path -LiteralPath $profiles)) { throw "No profiles to copy: $profiles" }
    $profileDestination = Join-Path $dir 'hdd\E'
    New-Item -ItemType Directory -Path $profileDestination -Force | Out-Null
    Copy-Item -LiteralPath $profiles -Destination $profileDestination -Recurse
}
@"
display_mode = 'windowed'
width = $Width
height = $Height
vsync = false
fps_cap = $Cap
fps60 = $(($Rate -ne "30").ToString().ToLowerInvariant())
unlocked_fps = $(($Rate -eq "unlocked").ToString().ToLowerInvariant())
skip_intros = true
skip_cutscenes = true
"@ | Set-Content -LiteralPath (Join-Path $dir 'settings.toml') -Encoding ascii
$saved = @{}
foreach ($name in 'MOHRS_START_LEVEL','MOHRS_MENU_PROBE','XBE_CAPTURE_DIR','MOHRS_EVENT_TRACE') { $saved[$name] = [Environment]::GetEnvironmentVariable($name) }
$env:MOHRS_START_LEVEL = $Level
$env:MOHRS_MENU_PROBE = $Script
$env:XBE_CAPTURE_DIR = 'captures'
$env:MOHRS_EVENT_TRACE = $(if ($EventTrace) { '1' } else { $null })
$exe = Join-Path $dir $(if ($Coop) { 'MOHRSCoop.exe' } else { 'MOHRS.exe' })
try {
    $p = Start-Process -FilePath $exe -WorkingDirectory $dir -WindowStyle Hidden -PassThru
    Start-Sleep -Seconds $Seconds
    $live = @(Get-Process MOHRS,MOHRSCoop -ErrorAction SilentlyContinue | Where-Object { $_.Path -and (Split-Path $_.Path) -eq $dir })
    "probe $tag : $($live.Count) running after $Seconds seconds"
} finally {
    $owned = @(Get-Process MOHRS,MOHRSCoop -ErrorAction SilentlyContinue | Where-Object { $_.Path -and (Split-Path $_.Path) -eq $dir })
    if ($owned.Count) {
        $owned | Stop-Process -Force
        $owned | Wait-Process -ErrorAction SilentlyContinue
    }
    foreach ($name in $saved.Keys) { [Environment]::SetEnvironmentVariable($name, $saved[$name]) }
}
$log = Join-Path $dir 'logs\mohrs.log'
if (Test-Path $log) {
    Select-String -LiteralPath $log -Pattern 'MOHRS_MENU_PROBE|PC options|Menus:|event:|\[error\]' | ForEach-Object Line
} else { throw "No game log: $dir" }
Get-ChildItem -LiteralPath (Join-Path $dir 'captures') -Recurse -Filter 'final*' -ErrorAction SilentlyContinue | ForEach-Object FullName
"results: $dir"
