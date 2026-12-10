@echo off
REM Wrapper to invoke make with STM32CubeIDE's toolchain on PATH.
REM Auto-discovers make.exe and arm-none-eabi-gcc.exe under the CubeIDE install.
REM
REM Usage: make_env.bat <make-args...>

setlocal enabledelayedexpansion

set "CUBEIDE_ROOT=F:\STM32CubeIDE\STM32CubeIDE_2.2.0\STM32CubeIDE"

REM ---- Locate make.exe ----
set "MAKE_BIN="
for /f "delims=" %%d in ('dir /b /ad "%CUBEIDE_ROOT%\plugins\com.st.stm32cube.ide.mcu.externaltools.make.win32_*" 2^>nul') do (
    if exist "%CUBEIDE_ROOT%\plugins\%%d\tools\bin\make.exe" (
        set "MAKE_BIN=%CUBEIDE_ROOT%\plugins\%%d\tools\bin"
    )
)
if "%MAKE_BIN%"=="" (
    echo [ERROR] make.exe not found under %CUBEIDE_ROOT%\plugins\
    exit /b 1
)

REM ---- Locate arm-none-eabi-gcc ----
set "GCC_BIN="
for /f "delims=" %%d in ('dir /b /ad "%CUBEIDE_ROOT%\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*" 2^>nul') do (
    if exist "%CUBEIDE_ROOT%\plugins\%%d\tools\bin\arm-none-eabi-gcc.exe" (
        set "GCC_BIN=%CUBEIDE_ROOT%\plugins\%%d\tools\bin"
    )
)
if "%GCC_BIN%"=="" (
    echo [ERROR] arm-none-eabi-gcc not found under %CUBEIDE_ROOT%\plugins\
    exit /b 1
)

REM ---- Prepend toolchain dirs to PATH ----
set "PATH=%MAKE_BIN%;%GCC_BIN%;%PATH%"

echo [make_env] MAKE_BIN = %MAKE_BIN%
echo [make_env] GCC_BIN  = %GCC_BIN%
echo [make_env] Running: make %*
echo.

REM Build in the parent directory (where the Makefile lives)
pushd "%~dp0.."

make %*
set "MAKE_RC=%ERRORLEVEL%"

popd
exit /b %MAKE_RC%
