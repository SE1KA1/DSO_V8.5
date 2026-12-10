@echo off
REM Appendix D PC UI launcher: create/use a local venv with PySide6 + pyserial.
setlocal
cd /d "%~dp0"

if not exist ".venv\Scripts\python.exe" (
    echo [run] creating .venv ...
    python -m venv .venv || goto :err
    ".venv\Scripts\python.exe" -m pip install --upgrade pip >nul
    ".venv\Scripts\python.exe" -m pip install -r requirements.txt || goto :err
)

".venv\Scripts\python.exe" freq_meter.py %*
exit /b %ERRORLEVEL%

:err
echo [run] setup failed: install Python 3.9+ and retry.
exit /b 1
