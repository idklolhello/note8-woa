# Flash the greatlte UEFI image to the Note8 BOOT partition over adb (TWRP).
#
# Writes only after the checks pass AND -Yes is given, so a bare run is a dry run.
#
#   .\flash-boot.ps1                              # checks + dry run
#   .\flash-boot.ps1 -Yes                         # write the image to BOOT
#   .\flash-boot.ps1 -Restore -Yes                # write backup\BOOT.img back
#
# The phone must be booted into TWRP with adb enabled.

param(
    [string]$Image = "$PSScriptRoot\boot-greatlte.img",
    [string]$BackupDir = "$PSScriptRoot\backup",
    [switch]$Restore,
    [switch]$NoBackup,
    [switch]$Yes
)

$ErrorActionPreference = "Stop"

if (-not $Restore -and -not (Test-Path $Image)) {
    $alt = Join-Path (Split-Path $PSScriptRoot -Parent) "out\boot-greatlte.img"
    if (Test-Path $alt) { $Image = $alt }
}

if ($Restore) { $Image = Join-Path $BackupDir "BOOT.img" }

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

if (-not (Test-Path $Image)) { Write-Host "Image not found: $Image" -ForegroundColor Red; exit 1 }
$adb = Find-Adb
if (-not $adb) { Write-Host "adb not found. Install platform-tools or put adb.exe in PATH." -ForegroundColor Red; exit 1 }

$devices = (& $adb devices) -join "`n"
if ($devices -notmatch "recovery") {
    Write-Host "Device is not in TWRP/recovery. Boot TWRP first; nothing was written." -ForegroundColor Yellow
    exit 1
}

$code = Adb @("shell", "getprop ro.product.device")
$model = Adb @("shell", "getprop ro.product.model")
$boot = Adb @("shell", "readlink -f /dev/block/by-name/BOOT")
if (-not $boot) { $boot = Adb @("shell", "readlink -f /dev/block/platform/11120000.ufs/by-name/BOOT") }

if ($code -ne "greatlte") {
    Write-Host "Wrong device: ro.product.device='$code', expected greatlte. Nothing was written." -ForegroundColor Red
    exit 1
}
if (-not $boot) { Write-Host "Could not resolve the BOOT partition. Nothing was written." -ForegroundColor Red; exit 1 }

$imgSize = (Get-Item $Image).Length
$imgHash = (Get-FileHash $Image -Algorithm SHA256).Hash
$devSize = [int64](Adb @("shell", "blockdev --getsize64 $boot"))

Write-Host "device      : $code ($model)"
Write-Host "BOOT block  : $boot ($devSize bytes)"
Write-Host "image       : $Image ($imgSize bytes)"
Write-Host "sha256      : $imgHash"

if ($devSize -lt $imgSize) { Write-Host "Image is larger than BOOT. Nothing was written." -ForegroundColor Red; exit 1 }

if (-not $Yes) {
    Write-Host "`nDry run: checks passed. Re-run with -Yes to write the image." -ForegroundColor Yellow
    exit 0
}

# Back up BOOT/EFS/RECOVERY once, before the first write.
if (-not $Restore -and -not $NoBackup) {
    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    foreach ($p in @("BOOT", "EFS", "RECOVERY")) {
        $dst = Join-Path $BackupDir "$p.img"
        if (Test-Path $dst) { Write-Host "backup exists: $dst" -ForegroundColor DarkGray; continue }
        $node = Adb @("shell", "readlink -f /dev/block/by-name/$p")
        if (-not $node) { Write-Host "WARN: no /dev/block/by-name/$p, skipping backup" -ForegroundColor Yellow; continue }
        Write-Host "backing up $p ..." -ForegroundColor Cyan
        Adb @("shell", "dd if=$node of=/tmp/$p.img bs=1M; sync") | Out-Null
        & $adb pull "/tmp/$p.img" $dst | Out-Null
        Adb @("shell", "rm -f /tmp/$p.img") | Out-Null
        if (-not (Test-Path $dst)) { throw "backup of $p failed, refusing to continue" }
    }
}

$remote = "/tmp/$(Split-Path $Image -Leaf)"
Adb @("push", $Image, $remote) | Out-Null
$remoteHash = (Adb @("shell", "sha256sum $remote")).Split(" ")[0].ToUpper()
if ($remoteHash -ne $imgHash) { Write-Host "Push hash mismatch ($remoteHash). Nothing was written." -ForegroundColor Red; exit 1 }

Write-Host "`nWriting $remote -> $boot ..." -ForegroundColor Cyan
Adb @("shell", "dd if=$remote of=$boot bs=1M conv=notrunc; sync; sync") | Out-Null

$readHash = (Adb @("shell", "dd if=$boot bs=1M count=$([math]::Ceiling($imgSize / 1MB)) 2>/dev/null | head -c $imgSize | sha256sum")).Split(" ")[0].ToUpper()
if ($readHash -ne $imgHash) {
    Write-Host "Read-back hash mismatch ($readHash)." -ForegroundColor Red
    Write-Host "Restore the stock image: .\flash-boot.ps1 -Restore -Yes" -ForegroundColor Yellow
    exit 1
}

Write-Host "Done: BOOT now holds the greatlte UEFI image (verified by read-back)." -ForegroundColor Green
Write-Host "Reboot the phone. To go back: .\flash-boot.ps1 -Restore -Yes"
