@echo off
setlocal
cd /d "%~dp0"
if not exist ".venv\Scripts\python.exe" (
    python -m venv .venv || goto :err
    ".venv\Scripts\python.exe" -m pip install -r requirements.txt || goto :err
)
".venv\Scripts\python.exe" usb3300_tool.py %*
exit /b %ERRORLEVEL%
:err
echo [run] setup failed: install Python 3.9+ and retry.
exit /b 1
