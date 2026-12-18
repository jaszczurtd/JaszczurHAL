@echo off
setlocal DisableDelayedExpansion

set "JH_ENTRY_DIR=%~dp0"
set "JH_MANAGED_PYTHON=%JH_ENTRY_DIR%..\..\.build\windows\venv\Scripts\python.exe"

for %%I in ("%JH_ENTRY_DIR%..\..") do set "JH_HAL_ROOT=%%~fI"
if not defined JH_COMPONENT_PYTHON if exist "%JH_MANAGED_PYTHON%" set "JH_COMPONENT_PYTHON=%JH_MANAGED_PYTHON%"
if defined JH_VSCODE_PYTHON set "JH_COMPONENT_PYTHON=%JH_VSCODE_PYTHON%"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%JH_HAL_ROOT%\scripts\jh.ps1" -ManagedEnvironment vscode --root "%JH_HAL_ROOT%" %*
exit /b %ERRORLEVEL%
