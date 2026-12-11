# Stage the signed Windows driver package into an already installed greatlte
# Windows image, using a WinPE offline pass.
#
#   .\install-drivers.ps1                       # dry run: checks the phone and the pack
#   .\install-drivers.ps1 -Yes                  # push the pack and reboot to WinPE
#   .\install-drivers.ps1 -Yes -DriversDir D:\note8-drivers
#
# The folder given by -DriversDir must contain one subfolder per driver, each
# with at least an .inf and the signed .sys/.cat files, e.g.
#
#   drivers\touch\Exynos8895Touch.inf
#   drivers\pen\Exynos8895Pen.inf
#   drivers\buttons\Exynos8895Buttons.inf
#   drivers\battery\Exynos8895Battery.inf
#   drivers\wifi\Exynos8895Wifi.inf
#   drivers\mali\Exynos8895MaliWddm.inf + maliumd_*.dll
#
# The phone must already have the test certificate in Root and TrustedPublisher
# (the image installed by this project does).
#
# -WinpeBcd is the BCD store that boots the WinPE RAM disk. It is part of the
# WinPE media and is not shipped in this repository.

param(
    [string]$DriversDir = "$PSScriptRoot\..\prebuilt\drivers",
    [string]$WinpeBcd = "$PSScriptRoot\..\prebuilt\bcd\BCD.winpe",
    [string]$WinpeScript = "$PSScriptRoot\winpe\install-drivers.cmd",
    [switch]$NoReboot,
    [switch]$Yes
)

$ErrorActionPreference = "Stop"

function Find-Adb {
    $candidates = @(
        "adb",
        "$env:USERPROFILE\Desktop\platform-tools\adb.exe",
        "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe",
        "$env:USERPROFILE\AppData\Local\Android\Sdk\platform-tools\adb.exe"
    )
    foreach ($c in $candidates) {
        $cmd = Get-Command $c -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
        if (Test-Path $c) { return $c }
    }
    return $null
}

function Adb([string[]]$Arguments) {
    $out = & $script:adb @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) { throw "adb $($Arguments -join ' ') failed: $out" }
    return ($out -join "`n").Trim()
}

if (-not (Test-Path $DriversDir)) { Write-Host "DriversDir not found: $DriversDir" -ForegroundColor Red; exit 1 }
if (-not (Test-Path $WinpeBcd)) { Write-Host "WinPE BCD not found: $WinpeBcd (pass -WinpeBcd)" -ForegroundColor Red; exit 1 }
if (-not (Test-Path $WinpeScript)) { Write-Host "WinPE script not found: $WinpeScript" -ForegroundColor Red; exit 1 }

$packs = Get-ChildItem $DriversDir -Directory | Where-Object { Get-ChildItem $_.FullName -Filter *.inf -File }
Write-Host "driver packs:"
$packs | ForEach-Object { Write-Host ("  {0}" -f $_.Name) }
if (-not $packs) { Write-Host "No driver folders with .inf under $DriversDir" -ForegroundColor Red; exit 1 }

$adb = Find-Adb
if (-not $adb) { Write-Host "adb not found." -ForegroundColor Red; exit 1 }

$devices = (& $adb devices) -join "`n"
if ($devices -notmatch "recovery") { Write-Host "Device is not in TWRP/recovery. Nothing was written." -ForegroundColor Yellow; exit 1 }

$code = Adb @("shell", "getprop ro.product.device")
if ($code -ne "greatlte") { Write-Host "Wrong device: '$code', expected greatlte. Nothing was written." -ForegroundColor Red; exit 1 }

$winData = Adb @("shell", "readlink -f /dev/block/by-name/WIN_DATA")
if (-not $winData) { $winData = "/dev/block/sda21" }

Write-Host "device    : greatlte"
Write-Host "WIN_DATA  : $winData"
Write-Host "pack      : $DriversDir"
Write-Host "winpe bcd : $WinpeBcd"

if (-not $Yes) {
    Write-Host "`nDry run: checks passed. Re-run with -Yes to stage the drivers and reboot to WinPE." -ForegroundColor Yellow
    exit 0
}

Adb @("shell", "mkdir -p /tmp/w; umount /tmp/w 2>/dev/null; mount -o rw $winData /tmp/w") | Out-Null
$mounted = Adb @("shell", "test -d /tmp/w/EFI/Microsoft/Boot && echo OK")
if ($mounted -notmatch "OK") { throw "WIN_DATA is mounted but has no EFI/Microsoft/Boot; refusing to continue" }

# Keep the working Windows BCD so the WinPE script can put it back.
$hasBak = Adb @("shell", "test -f /tmp/w/bak-pen/Microsoft/Boot/BCD && echo OK")
if ($hasBak -notmatch "OK") {
    Adb @("shell", "mkdir -p /tmp/w/bak-pen/Microsoft/Boot; cp /tmp/w/EFI/Microsoft/Boot/BCD /tmp/w/bak-pen/Microsoft/Boot/BCD; cp /tmp/w/EFI/Microsoft/Boot/bootmgfw.efi /tmp/w/bak-pen/Microsoft/Boot/bootmgfw.efi") | Out-Null
    Write-Host "saved the current BCD to bak-pen" -ForegroundColor DarkGray
}

Adb @("shell", "rm -rf /tmp/w/drivers; mkdir -p /tmp/w/drivers") | Out-Null
foreach ($p in $packs) {
    Write-Host "pushing $($p.Name) ..." -ForegroundColor Cyan
    & $adb push $p.FullName "/tmp/w/drivers/$($p.Name)" | Out-Null
}

# The cmd must reach the FAT with CRLF line endings.
$tmp = Join-Path $env:TEMP "install-drivers.cmd"
$text = [System.IO.File]::ReadAllText($WinpeScript) -replace "`r`n", "`n" -replace "`n", "`r`n"
[System.IO.File]::WriteAllText($tmp, $text, [System.Text.Encoding]::ASCII)
& $adb push $tmp "/tmp/w/install.cmd" | Out-Null

# The WinPE script needs the partition number of the Windows volume.
$partIndex = Adb @("shell", "sgdisk -p /dev/block/sda | awk '`$NF==`"WIN`"{print `$1}'")
if (-not $partIndex) { $partIndex = "23"; Write-Host "WARN: WIN partition not found in the GPT, assuming 23" -ForegroundColor Yellow }
$partTmp = Join-Path $env:TEMP "part.txt"
[System.IO.File]::WriteAllText($partTmp, $partIndex.Trim(), [System.Text.Encoding]::ASCII)
& $adb push $partTmp "/tmp/w/part.txt" | Out-Null

& $adb push $WinpeBcd "/tmp/w/EFI/Microsoft/Boot/BCD.winpe" | Out-Null
Adb @("shell", "cp /tmp/w/EFI/Microsoft/Boot/BCD.winpe /tmp/w/EFI/Microsoft/Boot/BCD; sync") | Out-Null

$check = Adb @("shell", "md5sum /tmp/w/install.cmd; ls /tmp/w/drivers")
Write-Host $check -ForegroundColor DarkGray

if ($NoReboot) {
    Write-Host "Staged. Reboot to WinPE manually when ready." -ForegroundColor Green
} else {
    Write-Host "Rebooting to WinPE; it will install the drivers and return to Windows." -ForegroundColor Green
    Adb @("reboot") | Out-Null
}
