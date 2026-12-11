@echo off
rem Offline driver install pass for greatlte (Galaxy Note8).
rem
rem Runs inside WinPE, started from the FAT (WIN_DATA) partition by startnet.
rem Installs the signed driver packages from W:\drivers into the offline
rem Windows image on Y:, clears the stale Wi-Fi device record so PnP binds the
rem package from the driver store, restores the Windows BCD and reboots.
setlocal EnableExtensions
set HERE=%~dp0
set LOG=%HERE%drivers.log
set WIN=Y:\Windows
set SYS=%WIN%\System32\config\SYSTEM

echo [drivers] restoring boot files first > "%LOG%"
date /t >> "%LOG%"
time /t >> "%LOG%"
if exist "%HERE%bak-pen\Microsoft\Boot\BCD" (
    copy /y "%HERE%bak-pen\Microsoft\Boot\BCD" "%HERE%EFI\Microsoft\Boot\BCD" >> "%LOG%" 2>&1
) else (
    echo DRIVERS_WARN: no bak-pen BCD >> "%LOG%"
)
if exist "%HERE%bak-pen\Microsoft\Boot\bootmgfw.efi" copy /y "%HERE%bak-pen\Microsoft\Boot\bootmgfw.efi" "%HERE%EFI\Microsoft\Boot\bootmgfw.efi" >> "%LOG%" 2>&1
if exist "%HERE%bak-pen\Microsoft\Boot\BCD" echo BOOT_FILES_RESTORED >> "%LOG%"

set WIN_PART=23
if exist "%HERE%part.txt" set /p WIN_PART=<"%HERE%part.txt"

> "%HERE%p23.txt" echo select disk 0
>> "%HERE%p23.txt" echo select partition %WIN_PART%
>> "%HERE%p23.txt" echo assign letter=Y
>> "%HERE%p23.txt" echo exit
diskpart /s "%HERE%p23.txt" >> "%LOG%" 2>&1
if not exist "%WIN%\System32\ntdll.dll" goto nowin

echo [drivers] adding packages to the offline driver store >> "%LOG%"
for %%D in (touch pen buttons battery wifi mali) do call :addpack %%D

dism /Image:Y:\ /Get-Drivers /Format:Table /English > "%HERE%drivers-list.txt" 2>&1

rem Wi-Fi quirk: DISM stages the package, but the device can stay at
rem ConfigFlags=0x40 with no service. Dropping the stale Enum key makes the
rem next boot re-detect WLN0 and install the package from the store.
if not exist "%SYS%" goto nosys
reg load HKLM\OFFSYS "%SYS%" >> "%LOG%" 2>&1
echo DRIVERS_SYS_LOAD_RC=%ERRORLEVEL% >> "%LOG%"
reg query "HKLM\OFFSYS\ControlSet001\Enum\ACPI\EXYN8897\0" >> "%LOG%" 2>&1
reg delete "HKLM\OFFSYS\ControlSet001\Enum\ACPI\EXYN8897" /f >> "%LOG%" 2>&1
echo DRIVERS_WIFI_ENUM_RC=%ERRORLEVEL% >> "%LOG%"
reg unload HKLM\OFFSYS >> "%LOG%" 2>&1

echo DRIVERS_OK >> "%LOG%"
echo.
echo [drivers] done - rebooting into Windows in 15 seconds
type "%LOG%"
ping -n 16 127.0.0.1 >nul 2>&1
wpeutil reboot
goto :eof

:addpack
if not exist "%HERE%drivers\%~1" goto :eof
echo --- %~1 --- >> "%LOG%"
dism /Image:Y:\ /Add-Driver /Driver:"%HERE%drivers\%~1" /Recurse /ForceUnsigned >> "%LOG%" 2>&1
echo DISM_%~1_RC=%ERRORLEVEL% >> "%LOG%"
goto :eof

:nosys
echo DRIVERS_FAIL: no SYSTEM hive on Y: >> "%LOG%"
type "%LOG%"
ping -n 15 127.0.0.1 >nul 2>&1
wpeutil reboot
goto :eof

:nowin
echo DRIVERS_FAIL: no Windows image on Y: >> "%LOG%"
type "%LOG%"
ping -n 15 127.0.0.1 >nul 2>&1
wpeutil reboot
