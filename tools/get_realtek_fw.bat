@echo off
setlocal EnableExtensions EnableDelayedExpansion
rem Downloads the Realtek RTL8761BU firmware (e.g. TP-Link UB600) from the official linux-firmware repository
rem and checks it, into an rtl_bt folder next to this script. Copy that folder to Hdd1:\Apps\Blue360\rtl_bt\.
rem Blue360 ships no Realtek files; licence: LICENCE.rtlwifi_firmware.txt (downloaded with them).
rem Pinned to the linux-firmware commit the loader was tested with; needs curl.exe and certutil (Windows 10/11).

set "LF_COMMIT=32e190be1d34feffceed9078325f28644f3788cc"
set "LF_URL=https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain"
set "OUT=%~dp0rtl_bt"

where curl.exe >nul 2>&1 || (echo curl.exe not found - Windows 10 or newer is needed. & goto :fail)
if not exist "%OUT%" mkdir "%OUT%" || goto :fail

call :get rtl_bt/rtl8761bu_fw.bin rtl8761bu_fw.bin 1d7a9597349ad89344fa16c1913d3e39e9a12e966e417ca16871bc79bbe59edb || goto :fail
call :get rtl_bt/rtl8761bu_config.bin rtl8761bu_config.bin 6c28a3f07c6a30ed208c4b64862a23f02b7d93543ea980edd24df16bab45095f || goto :fail
call :get LICENSES/LICENCE.rtlwifi_firmware.txt LICENCE.rtlwifi_firmware.txt a61351665b4f264f6c631364f85b907d8f8f41f8b369533ef4021765f9f3b62e || goto :fail

echo.
echo Done: "%OUT%"
echo Copy this rtl_bt folder to Hdd1:\Apps\Blue360\rtl_bt\ on the console and restart it.
pause
exit /b 0

:get
rem %1 = path in linux-firmware, %2 = local name, %3 = expected SHA-256
echo Downloading %2 ...
curl.exe -fsSL -o "%OUT%\%2" "%LF_URL%/%1?id=%LF_COMMIT%" || (echo Download failed: %1 & exit /b 1)
set "HASH="
for /f "skip=1 delims=" %%H in ('certutil -hashfile "%OUT%\%2" SHA256') do if not defined HASH set "HASH=%%H"
set "HASH=!HASH: =!"
if /i not "!HASH!"=="%3" (
    echo Checksum mismatch for %2 - file deleted.
    del "%OUT%\%2"
    exit /b 1
)
echo   OK
exit /b 0

:fail
echo.
echo Failed - see the message above.
pause
exit /b 1
