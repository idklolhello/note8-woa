<#
.SYNOPSIS
  Build a boot configuration store for the firmware to carry.

.DESCRIPTION
  The BCD on Windows install media boots through a RAM disk created from
  \sources\boot.wim, which is most of a gigabyte and is never going to fit in a
  boot partition. Asked for that and given nothing, the boot manager fails while
  still parsing its configuration - before it has a display - and exits, which is
  what "StartImage returned Invalid Parameter" was.

  This builds a store with one ordinary osloader entry instead, and turns the
  boot menu on. The boot manager then has something it can process, brings up its
  own graphics to show the menu, and only afterwards discovers that the loader
  the entry names is not there.

  Needs an elevated shell: bcdedit refuses to create a store otherwise, even one
  in a temporary file.

.EXAMPLE
  .\Tools\mkbcd.ps1
#>

param(
    [string]$Out = "$PSScriptRoot\..\Exynos8895Pkg\WinBoot\BCD"
)

$ErrorActionPreference = "Stop"

$identity  = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = New-Object Security.Principal.WindowsPrincipal($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "run this from an elevated PowerShell - bcdedit will not create a store otherwise"
}

$Out = [System.IO.Path]::GetFullPath($Out)
New-Item -ItemType Directory -Force -Path (Split-Path $Out) | Out-Null
Remove-Item $Out -ErrorAction SilentlyContinue

function Bcd { & bcdedit /store $Out @args 2>&1 }

& bcdedit /createstore $Out | Out-Null
if (-not (Test-Path $Out)) { throw "bcdedit did not create $Out" }

Bcd /create '{bootmgr}' /d "Windows Boot Manager" | Out-Null
Bcd /set '{bootmgr}' device boot | Out-Null

# The entry itself. The loader it names does not exist on the volume, and that
# is deliberate: the point is to get far enough for the boot manager to draw
# something, not to boot Windows.
$created = Bcd /create /d "Windows 11 ARM64" /application osloader
$guid = ([regex]'\{[0-9a-fA-F-]{36}\}').Match($created).Value
if (-not $guid) { throw "could not read the new entry's identifier from: $created" }

Bcd /set $guid device boot                                | Out-Null
Bcd /set $guid osdevice boot                              | Out-Null
Bcd /set $guid path \Windows\System32\winload.efi         | Out-Null
Bcd /set $guid systemroot \Windows                        | Out-Null
Bcd /set $guid detecthal Yes                              | Out-Null

Bcd /set '{bootmgr}' default $guid          | Out-Null
Bcd /set '{bootmgr}' displayorder $guid     | Out-Null
Bcd /set '{bootmgr}' displaybootmenu Yes    | Out-Null
Bcd /set '{bootmgr}' timeout 30             | Out-Null

Write-Host ""
Write-Host ("store written: {0} ({1} bytes)" -f $Out, (Get-Item $Out).Length) -ForegroundColor Green
Write-Host "entry: $guid" -ForegroundColor Cyan
Bcd /enum all | Select-Object -First 40
