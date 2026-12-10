@echo off
rem Build every Exp\LabXX\MDK-ARM\*.uvprojx with Keil UV4.
rem Requires UV4.exe in PATH and an activated MDK license (self-hosted runner).
setlocal enabledelayedexpansion

set ROOT=%~dp0..
set FAIL=0
set BUILT=0

for /d %%D in ("%ROOT%\Lab[0-9][0-9]_*") do (
    if exist "%%D\MDK-ARM\*.uvprojx" (
        for %%F in ("%%D\MDK-ARM\*.uvprojx") do (
            echo ===== %%~nxD / %%~nxF =====
            UV4.exe -b "%%F" -j0 -o "%%D\MDK-ARM\build.log"
            if errorlevel 1 (
                echo ERROR: %%~nxD build failed
                set /a FAIL+=1
            ) else (
                set /a BUILT+=1
            )
        )
    )
)

if %BUILT%==0 (
    echo "No Keil projects yet; skipping Keil build (M1 baseline)."
    exit /b 0
)

echo built=%BUILT% failed=%FAIL%
if %FAIL% neq 0 exit /b 1
exit /b 0
