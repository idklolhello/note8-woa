@echo off
rem Unattended Windows install for the Galaxy Note8 (greatlte).
rem
rem Runs inside WinPE, started from the FAT WIN_DATA partition. It formats the
rem Windows target, applies the image that sits next to this script, writes the
rem boot files back onto WIN_DATA, installs the in-tree drivers, imports the
rem test certificate and reboots.
rem
rem Files this script expects on the WinPE volume (WIN_DATA, W: in WinPE):
rem   sources\install.esd        Windows image (one index)
rem   drivers\ufs\...            boot-start UFS package + note8-woa-code.cer
rem   drivers\touch|pen|...      other signed packages
rem   part.txt                   partition number of the Windows target
rem   index.txt                  image index inside install.esd
rem   thumb.txt                  test certificate thumbprint
setlocal EnableExtensions
set HERE=%~dp0
set HEREVOL=%HERE:~0,2%
set LOG=%HERE%install.log
set ESD=%HERE%sources\install.esd
set BCD=%HERE%EFI\Microsoft\Boot\BCD
set IMAGE_INDEX=2
set THUMB=
set WIN_PART=23
if exist "%HERE%index.txt" set /p IMAGE_INDEX=<"%HERE%index.txt"
if exist "%HERE%thumb.txt" set /p THUMB=<"%HERE%thumb.txt"
if exist "%HERE%part.txt" set /p WIN_PART=<"%HERE%part.txt"

echo ================================================== > "%LOG%"
echo Sexynos-WOA greatlte install                        >> "%LOG%"
echo port by idklolhello                               >> "%LOG%"
date /t >> "%LOG%"
time /t >> "%LOG%"
echo booted from: %HERE% >> "%LOG%"
echo image: %ESD% index %IMAGE_INDEX% >> "%LOG%"
echo win partition: %WIN_PART% >> "%LOG%"

rem ---- must be exactly one disk (the phone). Never guess if another appears.
> "%HERE%ld.txt" echo list disk
diskpart /s "%HERE%ld.txt" > "%HERE%ld.out" 2>&1
set NDISK=
for /f %%a in ('find /c "Online" ^< "%HERE%ld.out"') do set NDISK=%%a
echo disks found: %NDISK% >> "%LOG%"
type "%HERE%ld.out" >> "%LOG%"
if not "%NDISK%"=="1" goto multi
if not exist "%ESD%" goto noesd

> "%HERE%pre.txt" echo select disk 0
>> "%HERE%pre.txt" echo list disk
>> "%HERE%pre.txt" echo list volume
>> "%HERE%pre.txt" echo exit
diskpart /s "%HERE%pre.txt" >> "%LOG%" 2>&1

echo.
echo [install] formatting target partition %WIN_PART% as NTFS
echo [install] formatting partition %WIN_PART% >> "%LOG%"
> "%HERE%fmt.txt" echo select disk 0
>> "%HERE%fmt.txt" echo select partition %WIN_PART%
>> "%HERE%fmt.txt" echo format fs=ntfs quick label=WIN
>> "%HERE%fmt.txt" echo assign letter=Y
>> "%HERE%fmt.txt" echo exit
diskpart /s "%HERE%fmt.txt" >> "%LOG%" 2>&1

> "%HERE%post.txt" echo select disk 0
>> "%HERE%post.txt" echo list volume
>> "%HERE%post.txt" echo exit
diskpart /s "%HERE%post.txt" >> "%LOG%" 2>&1

if not exist Y:\ goto fmtfail
md Y:\scratch 2>nul

echo.
echo [install] applying image to Y: - 30 to 60 minutes, silence is normal
echo [install] applying image >> "%LOG%"
dism /Apply-Image /ImageFile:"%ESD%" /Index:%IMAGE_INDEX% /ApplyDir:Y:\ /ScratchDir:Y:\scratch /LogPath:%HERE%dism-apply.log >> "%LOG%" 2>&1
if errorlevel 1 goto applyfail
if not exist Y:\Windows\System32\ntdll.dll goto applyfail

echo.
echo [install] boot files on %HEREVOL% (WIN_DATA)
echo [install] boot files >> "%LOG%"
if not exist "%HERE%EFI\Microsoft\Boot\BCD" goto nobcdbak
if exist "%HERE%EFI\Microsoft\Boot\BCD.winpe" goto nobcdbak
copy /y "%HERE%EFI\Microsoft\Boot\BCD" "%HERE%EFI\Microsoft\Boot\BCD.winpe" >> "%LOG%" 2>&1
:nobcdbak
bcdboot Y:\Windows /s %HEREVOL% /f UEFI >> "%LOG%" 2>&1
if not exist "%HERE%EFI\Microsoft\Boot\bootmgfw.efi" goto bcdfail
if not exist "%BCD%" goto bcdfail
bcdedit /store "%BCD%" /set {default} testsigning on >> "%LOG%" 2>&1
bcdedit /store "%BCD%" /set {default} nointegritychecks on >> "%LOG%" 2>&1
bcdedit /store "%BCD%" /enum all >> "%LOG%" 2>&1

echo.
echo [install] drivers into the installed image
echo [install] drivers >> "%LOG%"
for %%D in (ufs touch pen buttons battery wifi mali) do call :addpack %%D
dism /Image:Y:\ /Get-Drivers /Format:Table >> "%LOG%" 2>&1

echo.
echo [install] test certificate into the installed image
echo [install] certificate >> "%LOG%"
if "%THUMB%"=="" goto nocert
certutil -addstore -f Root "%HERE%drivers\ufs\note8-woa-code.cer" >> "%LOG%" 2>&1
certutil -addstore -f TrustedPublisher "%HERE%drivers\ufs\note8-woa-code.cer" >> "%LOG%" 2>&1
reg load HKLM\OFF Y:\Windows\System32\config\SOFTWARE >> "%LOG%" 2>&1
reg copy "HKLM\SOFTWARE\Microsoft\SystemCertificates\Root\Certificates\%THUMB%" "HKLM\OFF\Microsoft\SystemCertificates\Root\Certificates\%THUMB%" /s /f >> "%LOG%" 2>&1
reg copy "HKLM\SOFTWARE\Microsoft\SystemCertificates\TrustedPublisher\Certificates\%THUMB%" "HKLM\OFF\Microsoft\SystemCertificates\TrustedPublisher\Certificates\%THUMB%" /s /f >> "%LOG%" 2>&1
reg query "HKLM\OFF\Microsoft\SystemCertificates\Root\Certificates\%THUMB%" >> "%LOG%" 2>&1
reg add "HKLM\OFF\Microsoft\Windows\CurrentVersion\OOBE" /v BypassNRO /t REG_DWORD /d 1 /f >> "%LOG%" 2>&1
reg add "HKLM\OFF\Microsoft\Windows\Dwm" /v OverlayTestMode /t REG_DWORD /d 5 /f >> "%LOG%" 2>&1

rem Branding: the port shows up in Settings - System - About.
reg add "HKLM\OFF\Microsoft\Windows\CurrentVersion\OEMInformation" /v Manufacturer /t REG_SZ /d "idklolhello" /f >> "%LOG%" 2>&1
reg add "HKLM\OFF\Microsoft\Windows\CurrentVersion\OEMInformation" /v Model /t REG_SZ /d "Galaxy Note8 (greatlte) - Sexynos-WOA" /f >> "%LOG%" 2>&1
reg add "HKLM\OFF\Microsoft\Windows\CurrentVersion\OEMInformation" /v SupportURL /t REG_SZ /d "https://github.com/idklolhello/note8-woa" /f >> "%LOG%" 2>&1
reg add "HKLM\OFF\Microsoft\Windows NT\CurrentVersion" /v RegisteredOwner /t REG_SZ /d "idklolhello" /f >> "%LOG%" 2>&1
reg add "HKLM\OFF\Microsoft\Windows NT\CurrentVersion" /v RegisteredOrganization /t REG_SZ /d "Sexynos-WOA" /f >> "%LOG%" 2>&1
reg unload HKLM\OFF >> "%LOG%" 2>&1
:nocert

echo.
echo [install] verifying
if exist Y:\Windows\System32\drivers\Exynos8895Ufs.sys (echo DRIVER_PRESENT >> "%LOG%") else (echo DRIVER_MISSING >> "%LOG%")
reg load HKLM\OFFSYS Y:\Windows\System32\config\SYSTEM >> "%LOG%" 2>&1
reg query "HKLM\OFFSYS\ControlSet001\Services\Exynos8895Ufs" >> "%LOG%" 2>&1
reg unload HKLM\OFFSYS >> "%LOG%" 2>&1
if exist Y:\Windows\System32\ntdll.dll (echo IMAGE_OK >> "%LOG%") else (echo IMAGE_MISSING >> "%LOG%")
if exist "%HERE%EFI\Microsoft\Boot\bootmgfw.efi" (echo LOADER_ON_WINDATA >> "%LOG%") else (echo LOADER_MISSING >> "%LOG%")

echo INSTALL_OK >> "%LOG%"
echo.
echo [install] INSTALL_OK - rebooting into Windows in 10 seconds
type "%LOG%"
ping -n 11 127.0.0.1 >nul 2>&1
wpeutil reboot
goto :eof

:addpack
if not exist "%HERE%drivers\%~1" goto :eof
if not exist "%HERE%drivers\%~1\*.inf" goto :eof
echo --- %~1 --- >> "%LOG%"
dism /Image:Y:\ /Add-Driver /Driver:"%HERE%drivers\%~1" /Recurse /ForceUnsigned >> "%LOG%" 2>&1
echo DISM_%~1_RC=%ERRORLEVEL% >> "%LOG%"
goto :eof

:multi
echo INSTALL_FAIL: disk count %NDISK% >> "%LOG%"
goto abort
:noesd
echo INSTALL_FAIL: image not found >> "%LOG%"
goto abort
:fmtfail
echo INSTALL_FAIL: format failed >> "%LOG%"
goto abort
:applyfail
echo INSTALL_FAIL: apply failed >> "%LOG%"
goto abort
:bcdfail
echo INSTALL_FAIL: bcdboot failed >> "%LOG%"
goto abort

:abort
echo.
echo [install] FAILED. Log follows; it is also saved as install.log on this volume.
type "%LOG%"
echo.
echo [install] stopped. Press any key to reboot; the log stays on this volume.
pause >nul
wpeutil reboot
