# Full "from scratch" Windows 11 ARM64 install for the Galaxy Note8 (greatlte).
#
# The phone must be in TWRP with adb. The script:
#   1. verifies the device;
#   2. backs up EFS / BOOT / RECOVERY and the GPT;
#   3. optionally rebuilds the GPT (EXPERIMENTAL - erases Android);
#   4. builds a WinPE from your Windows ISO and injects the UFS driver + cert;
#   5. copies the WinPE media, the Windows image and the drivers to WIN_DATA;
#   6. flashes the greatlte UEFI image to BOOT;
#   7. reboots. WinPE applies Windows, installs the drivers and reboots again.
#
#   .\install-windows.ps1 -Iso D:\win11arm64.iso -Yes
#   .\install-windows.ps1 -Iso ... -CreatePartitions -ConfirmErase "ERASE NOTE8" -Yes
#
# Requires: an elevated PowerShell (DISM), adb, a Windows 11 ARM64 ISO, and
# this project's signed driver payload in .\payload (ufs boot package + cert)
# and .\drivers (the other packages).
#
# This script writes to the phone. Run it with -Yes only when you mean it.

param(
    [Parameter(Mandatory=$true)][string]$Iso,
    [int]$Index = 0,
    [string]$BootImage = "$PSScriptRoot\..\prebuilt\boot-greatlte.img",
    [string]$DriversDir = "$PSScriptRoot\..\prebuilt\drivers",
    [string]$UfsBootDir = "$PSScriptRoot\..\prebuilt\drivers\ufs",
    [string]$Cert = "$PSScriptRoot\..\prebuilt\note8-woa-code.cer",
    [string]$WorkDir = "$env:SystemDrive\note8-install",
    [string]$BackupDir = "$PSScriptRoot\backup",
    [switch]$CreatePartitions,
    [string]$ConfirmErase = "",
    [switch]$KeepMedia,
    [switch]$Yes
)

$ErrorActionPreference = "Stop"

# ---------------------------------------------------------------- helpers ---
function Find-Adb {
    $candidates = @("adb",
        "$env:USERPROFILE\Desktop\platform-tools\adb.exe",
        "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe")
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
function Need([string]$what, [string]$path) {
    if (-not (Test-Path $path)) { throw "$what not found: $path" }
}
function Run([scriptblock]$block) {
    & $block
    if ($LASTEXITCODE -ne 0) { throw "command failed (exit $LASTEXITCODE)" }
}

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not (New-Object Security.Principal.WindowsPrincipal($identity)).IsInRole(
        [Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "run this from an elevated PowerShell (DISM needs administrator rights)"
}

Need "ISO" $Iso
Need "boot image ($BootImage)" $BootImage
Need "driver folder" $DriversDir
Need "UFS boot package" $UfsBootDir
Need "certificate" $Cert

$adb = Find-Adb
if (-not $adb) { throw "adb not found" }
$devices = (& $adb devices) -join "`n"
if ($devices -notmatch "recovery") { throw "the phone is not in TWRP/recovery" }

$code = Adb @("shell", "getprop ro.product.device")
if ($code -ne "greatlte") { throw "wrong device: '$code', expected greatlte" }
$ss = [int](Adb @("shell", "blockdev --getss /dev/block/sda"))
$sz = [int64](Adb @("shell", "blockdev --getsz /dev/block/sda"))
if ($ss -ne 4096) { throw "logical sector size is $ss, expected 4096" }
if ($sz -ne 15616000) {
    Write-Host "WARN: disk has $sz sectors; the reference Note8 has 15,616,000." -ForegroundColor Yellow
    Write-Host "      The layout is computed from the real GPT, so this is fine unless the disk is wrong." -ForegroundColor Yellow
}

if ($CreatePartitions) {
    foreach ($tool in @("sgdisk", "mkfs.fat", "awk", "dd", "sync")) {
        $have = Adb @("shell", "command -v $tool || true")
        if (-not $have) { throw "$tool is not available in this TWRP; cannot repartition" }
    }
}

$winData = Adb @("shell", "readlink -f /dev/block/by-name/WIN_DATA")
if (-not $winData) { throw "WIN_DATA partition not found; use -CreatePartitions on a stock phone" }

Write-Host "device    : greatlte, $sz sectors x $ss bytes"
Write-Host "WIN_DATA  : $winData"
Write-Host "ISO       : $Iso"
Write-Host "index     : $(if ($Index) { $Index } else { 'auto' })"
Write-Host "work dir  : $WorkDir"

if (-not $Yes) {
    Write-Host "`nDry run: checks passed. Re-run with -Yes to build the media and write the phone." -ForegroundColor Yellow
    exit 0
}

if ($CreatePartitions -and $ConfirmErase -ne "ERASE NOTE8") {
    throw "-CreatePartitions erases Android. Repeat with -ConfirmErase `"ERASE NOTE8`"."
}

# ----------------------------------------------------------------- backup ---
New-Item -ItemType Directory -Force $BackupDir | Out-Null
foreach ($p in @("EFS", "BOOT", "RECOVERY")) {
    $dst = Join-Path $BackupDir "$p.img"
    if (Test-Path $dst) { Write-Host "backup exists: $dst" -ForegroundColor DarkGray; continue }
    $node = Adb @("shell", "readlink -f /dev/block/by-name/$p")
    if (-not $node) { Write-Host "WARN: no $p partition" -ForegroundColor Yellow; continue }
    Write-Host "backing up $p ..." -ForegroundColor Cyan
    Adb @("shell", "dd if=$node of=/tmp/$p.img bs=1M; sync") | Out-Null
    & $adb pull "/tmp/$p.img" $dst | Out-Null
    Adb @("shell", "rm -f /tmp/$p.img") | Out-Null
    if (-not (Test-Path $dst)) { throw "backup of $p failed" }
}
Write-Host "backing up GPT ..." -ForegroundColor Cyan
Adb @("shell", "sgdisk --backup=/tmp/sda-gpt.bak /dev/block/sda") | Out-Null
& $adb pull "/tmp/sda-gpt.bak" (Join-Path $BackupDir "sda-gpt.bak") | Out-Null

# -------------------------------------------------------- partition layout ---
if ($CreatePartitions) {
    Write-Host "`n=== rebuilding GPT (erases Android) ===" -ForegroundColor Red
    $script = @'
set -e
DISK=/dev/block/sda
P="$(sgdisk -p $DISK)"
idx()   { echo "$P" | awk -v n="$1" '$NF==n {print $1}'; }
start() { echo "$P" | awk -v n="$1" '$NF==n {print $2}'; }
end()   { echo "$P" | awk -v n="$1" '$NF==n {print $3}'; }
for n in SYSTEM CACHE HIDDEN OMR CP_DEBUG NAD_FW USERDATA; do
  [ -n "$(idx $n)" ] || { echo "MISSING:$n"; exit 1; }
done
WS=$(start SYSTEM); WE=$(end NAD_FW)
US=$(start USERDATA); UE=$(end USERDATA)
echo "win_data=$WS-$WE esp=$US-$((US+65535)) win=$((US+65536))-$UE"
sgdisk --delete=$(idx SYSTEM) --delete=$(idx CACHE) --delete=$(idx HIDDEN) \
       --delete=$(idx OMR) --delete=$(idx CP_DEBUG) --delete=$(idx NAD_FW) \
       --delete=$(idx USERDATA) "$DISK"
num() { sgdisk -p "$DISK" | awk -v s="$1" '$2==s {print $1}'; }
sgdisk --new=0:$WS:$WE "$DISK"
A=$(num $WS)
sgdisk --typecode=$A:0700 --change-name=$A:WIN_DATA "$DISK"
sgdisk --new=0:$US:$((US+65535)) "$DISK"
B=$(num $US)
sgdisk --typecode=$B:0700 --change-name=$B:ESP "$DISK"
sgdisk --new=0:$((US+65536)):$UE "$DISK"
C=$(num $((US+65536)))
sgdisk --typecode=$C:0700 --change-name=$C:WIN "$DISK"
sync
blockdev --rereadpt "$DISK" 2>/dev/null || true
command -v partprobe >/dev/null 2>&1 && partprobe "$DISK" || true
sleep 1
sgdisk -p "$DISK"
'@
    $tmp = Join-Path $env:TEMP "create-gpt.sh"
    [System.IO.File]::WriteAllText($tmp, ($script -replace "`r`n", "`n"), (New-Object System.Text.UTF8Encoding($false)))
    & $adb push $tmp "/tmp/create-gpt.sh" | Out-Null
    $out = Adb @("shell", "sh /tmp/create-gpt.sh")
    Write-Host $out -ForegroundColor DarkGray
    $winData = Adb @("shell", "readlink -f /dev/block/by-name/WIN_DATA")
    if (-not $winData) { throw "WIN_DATA is missing after repartition" }
    Adb @("shell", "umount /tmp/w 2>/dev/null; mkfs.fat -F 32 -n WINPE $winData") | Out-Null
}

# ------------------------------------------------------------- ISO + image ---
New-Item -ItemType Directory -Force $WorkDir | Out-Null
$media = Join-Path $WorkDir "media"
$isoRoot = $null
$mountedHere = $false
$mounted = Get-DiskImage -ImagePath $Iso -ErrorAction SilentlyContinue
if ($mounted -and $mounted.Attached) {
    $isoRoot = (Get-Volume -DiskImage $mounted).DriveLetter + ":\"
} else {
    $mounted = Mount-DiskImage -ImagePath $Iso -PassThru
    $mountedHere = $true
    Start-Sleep -Seconds 2
    $isoRoot = (Get-Volume -DiskImage $mounted).DriveLetter + ":\"
}
if (-not $isoRoot) { throw "could not mount $Iso" }
Write-Host "ISO mounted at $isoRoot" -ForegroundColor DarkGray

$srcImage = Join-Path $isoRoot "sources\install.wim"
if (-not (Test-Path $srcImage)) { $srcImage = Join-Path $isoRoot "sources\install.esd" }
Need "install.wim/esd inside the ISO" $srcImage

if (-not $Index) {
    $info = (& dism /English "/Get-WimInfo:$srcImage") -join "`n"
    if ($LASTEXITCODE -ne 0) { throw "dism could not read $srcImage" }
    $best = $null
    $fallback = $null
    foreach ($b in ($info -split "Index : ")) {
        $n = 0
        [void][int]::TryParse((($b -split "`n")[0]).Trim(), [ref]$n)
        if (-not $n) { continue }
        if ($b -notmatch "(?im)^Architecture\s*:\s*arm64") { continue }
        if (-not $fallback) { $fallback = $n }
        if ($b -match "(?im)^Name\s*:.*\bPro\b") { $best = $n; break }
    }
    if (-not $best) { $best = $fallback }
    if (-not $best) {
        Write-Host "images in $srcImage :" -ForegroundColor Yellow
        $info -split "`n" | Where-Object { $_ -match "^Index|^Name|^Architecture" } | ForEach-Object { Write-Host "  $_" }
        throw "no arm64 image index found; pass -Index"
    }
    $Index = $best
}
Write-Host "image index: $Index" -ForegroundColor Cyan

New-Item -ItemType Directory -Force (Join-Path $media "sources") | Out-Null
$esd = Join-Path $media "sources\install.esd"
if ($srcImage -match "\.esd$" -and (Get-Item $srcImage).Length -lt 4GB) {
    Copy-Item $srcImage $esd -Force
} else {
    Write-Host "exporting index $Index to install.esd (a few minutes) ..." -ForegroundColor Cyan
    Remove-Item $esd -ErrorAction SilentlyContinue
    Run { dism /English "/Export-Image" "/SourceImageFile:$srcImage" "/SourceIndex:$Index" "/DestinationImageFile:$esd" "/Compress:recovery" "/CheckIntegrity" }
}
if ((Get-Item $esd).Length -ge 4GB) { throw "install.esd is 4 GiB or more, FAT32 cannot hold it" }

# -------------------------------------------------------------- WinPE build ---
Write-Host "building WinPE ..." -ForegroundColor Cyan
$bootwim = Join-Path $media "sources\boot.wim"
Copy-Item (Join-Path $isoRoot "sources\boot.wim") $bootwim -Force
(Get-Item $bootwim).IsReadOnly = $false

$mount = Join-Path $WorkDir "pe-mount"
if (Test-Path $mount) { Run { dism /English "/Unmount-Wim" "/MountDir:$mount" "/Discard" } }
New-Item -ItemType Directory -Force $mount | Out-Null
Run { dism /English "/Mount-Wim" "/WimFile:$bootwim" "/Index:1" "/MountDir:$mount" }

$peUfs = Join-Path $mount "drivers\ufs"
New-Item -ItemType Directory -Force $peUfs | Out-Null
Copy-Item "$UfsBootDir\*" $peUfs -Force
Copy-Item $Cert $peUfs -Force

$startnet = @'
@echo off
echo.
echo  ============================================
echo   Sexynos-WOA WinPE - Galaxy Note8 greatlte
echo   port by idklolhello
echo  ============================================
wpeinit
echo  [1] loading the UFS driver
drvload X:\drivers\ufs\Exynos8895Ufs.inf
echo  [2] volumes that exist:
for %%D in (C D E F G H I J K L M N O P Q R S T U V W Y Z) do if exist %%D:\ echo      %%D:
echo  [3] looking for install.cmd
for %%D in (C D E F G H I J K L M N O P Q R S T U V W Y Z) do if exist %%D:\install.cmd call %%D:\install.cmd
echo  [4] no install.cmd found, shell below
cmd.exe
'@
Set-Content -Path (Join-Path $mount "Windows\System32\startnet.cmd") -Value $startnet -Encoding ASCII
$winpeshl = @'
[LaunchApps]
%SYSTEMROOT%\system32\cmd.exe, /k %SYSTEMROOT%\system32\startnet.cmd
'@
Set-Content -Path (Join-Path $mount "Windows\System32\winpeshl.ini") -Value $winpeshl -Encoding ASCII

# Trust the test certificate inside WinPE before drvload runs.
$c = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($Cert)
$tp = $c.Thumbprint
foreach ($s in @("Root", "TrustedPublisher")) {
    $st = New-Object System.Security.Cryptography.X509Certificates.X509Store($s, "LocalMachine")
    $st.Open("ReadWrite"); $st.Add($c); $st.Close()
}
Run { reg load HKLM\OFFLINE_SW (Join-Path $mount "Windows\System32\config\SOFTWARE") }
foreach ($s in @("Root", "TrustedPublisher")) {
    Run { reg copy "HKLM\SOFTWARE\Microsoft\SystemCertificates\$s\Certificates\$tp" "HKLM\OFFLINE_SW\Microsoft\SystemCertificates\$s\Certificates\$tp" /s /f }
}
[gc]::Collect(); [gc]::WaitForPendingFinalizers()
Run { reg unload HKLM\OFFLINE_SW }
Run { dism /English "/Unmount-Wim" "/MountDir:$mount" "/Commit" }
foreach ($s in @("Root", "TrustedPublisher")) {
    $st = New-Object System.Security.Cryptography.X509Certificates.X509Store($s, "LocalMachine")
    $st.Open("ReadWrite")
    $found = $st.Certificates | Where-Object { $_.Thumbprint -eq $tp }
    if ($found) { $st.Remove($found) }
    $st.Close()
}

# ------------------------------------------------------------ media layout ---
Write-Host "assembling the WinPE media ..." -ForegroundColor Cyan
Copy-Item (Join-Path $isoRoot "efi") $media -Recurse -Force
Copy-Item (Join-Path $isoRoot "boot") $media -Recurse -Force
Copy-Item (Join-Path $isoRoot "efi\microsoft\boot\bcd") (Join-Path $media "EFI\Microsoft\Boot\BCD") -Force

New-Item -ItemType Directory -Force (Join-Path $media "drivers") | Out-Null
Copy-Item "$DriversDir\*" (Join-Path $media "drivers") -Recurse -Force
New-Item -ItemType Directory -Force (Join-Path $media "drivers\ufs") | Out-Null
Copy-Item "$UfsBootDir\*" (Join-Path $media "drivers\ufs") -Force
Copy-Item $Cert (Join-Path $media "drivers\ufs\note8-woa-code.cer") -Force

Set-Content -Path (Join-Path $media "index.txt") -Value $Index -Encoding ASCII
Set-Content -Path (Join-Path $media "thumb.txt") -Value $tp -Encoding ASCII

$partIndex = Adb @("shell", "sgdisk -p /dev/block/sda | awk '`$NF==`"WIN`"{print `$1}'")
if (-not $partIndex) { throw "WIN partition not found; use -CreatePartitions on a stock phone" }
Set-Content -Path (Join-Path $media "part.txt") -Value $partIndex.Trim() -Encoding ASCII
Write-Host "WIN partition index: $partIndex" -ForegroundColor DarkGray

$cmd = Get-Content "$PSScriptRoot\winpe\install-windows.cmd" -Raw
[System.IO.File]::WriteAllText((Join-Path $media "install.cmd"),
    ($cmd -replace "`r`n", "`n" -replace "`n", "`r`n"), [System.Text.Encoding]::ASCII)

# ------------------------------------------------------------------ write ---
Write-Host "`n=== writing WIN_DATA ===" -ForegroundColor Cyan
Adb @("shell", "umount /tmp/w 2>/dev/null; mkdir -p /tmp/w; mount -o rw $winData /tmp/w") | Out-Null
Adb @("shell", "cd /tmp/w && rm -rf EFI efi boot sources drivers install.cmd index.txt thumb.txt part.txt *.log *.txt") | Out-Null
foreach ($item in Get-ChildItem $media) {
    Write-Host "pushing $($item.Name) ..." -ForegroundColor DarkGray
    & $adb push $item.FullName "/tmp/w/$(Split-Path $item.FullName -Leaf)" | Out-Null
}
foreach ($must in @("install.cmd", "sources\install.esd", "sources\boot.wim", "EFI\Microsoft\Boot\BCD")) {
    $check = Adb @("shell", "test -f /tmp/w/$($must -replace '\\','/') && echo OK")
    if ($check -notmatch "OK") { throw "missing on WIN_DATA: $must" }
}
Adb @("shell", "sync") | Out-Null

Write-Host "`n=== flashing BOOT ===" -ForegroundColor Cyan
$remote = "/tmp/boot-greatlte.img"
& $adb push $BootImage $remote | Out-Null
$imgHash = (Get-FileHash $BootImage -Algorithm SHA256).Hash
$rh = (Adb @("shell", "sha256sum $remote")).Split(" ")[0].ToUpper()
if ($rh -ne $imgHash) { throw "boot image push mismatch" }
$bootNode = Adb @("shell", "readlink -f /dev/block/by-name/BOOT")
Adb @("shell", "dd if=$remote of=$bootNode bs=1M conv=notrunc; sync; sync") | Out-Null
$read = (Adb @("shell", "dd if=$bootNode bs=1M count=$([math]::Ceiling((Get-Item $BootImage).Length/1MB)) 2>/dev/null | head -c $((Get-Item $BootImage).Length) | sha256sum")).Split(" ")[0].ToUpper()
if ($read -ne $imgHash) { throw "BOOT read-back mismatch" }
Write-Host "BOOT written and verified" -ForegroundColor Green

if ($mountedHere) {
    Dismount-DiskImage -ImagePath $Iso -ErrorAction SilentlyContinue | Out-Null
    Write-Host "ISO dismounted" -ForegroundColor DarkGray
}

Write-Host "`nDone. Rebooting to WinPE; it will install Windows and reboot." -ForegroundColor Green
Adb @("reboot") | Out-Null
