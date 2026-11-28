@echo off
setlocal DisableDelayedExpansion

set "JH_ENTRY_DIR=%~dp0"
set "JH_ENTRY_PY=%JH_ENTRY_DIR%jh_vscode.py"
set "JH_MANAGED_PYTHON=%JH_ENTRY_DIR%..\..\.build\windows\venv\Scripts\python.exe"


set "JH_PYTHON_CHECK=from serial.tools import list_ports"
set "JH_PYTHON_REQUIREMENT=Python 3 with pyserial"
if /i "%~1"=="build" goto build_check
if /i "%~1"=="build-debug" goto build_check
if /i "%~1"=="debug" goto build_check
goto select_python

:build_check
set "JH_PYTHON_REQUIREMENT=Python 3"
set "JH_PYTHON_CHECK=import sys; raise SystemExit(sys.version_info.major != 3)"

:select_python
if defined JH_VSCODE_PYTHON goto check_explicit

if exist "%JH_MANAGED_PYTHON%" (
    "%JH_MANAGED_PYTHON%" -c "%JH_PYTHON_CHECK%" >nul 2>&1
    if not errorlevel 1 (
        set "JH_SELECTED_PYTHON=%JH_MANAGED_PYTHON%"
        goto run_path
    )
)

where py >nul 2>&1
if not errorlevel 1 (
    py -3 -c "%JH_PYTHON_CHECK%" >nul 2>&1
    if not errorlevel 1 goto run_py
)

where python >nul 2>&1
if not errorlevel 1 (
    python -c "%JH_PYTHON_CHECK%" >nul 2>&1
    if not errorlevel 1 goto run_python
)

1>&2 echo error: Windows host setup is incomplete; %JH_PYTHON_REQUIREMENT% was not found.
1>&2 echo Set JH_VSCODE_PYTHON or prepare the managed JaszczurHAL environment.
exit /b 8

:check_explicit
"%JH_VSCODE_PYTHON%" -c "%JH_PYTHON_CHECK%" >nul 2>&1
if errorlevel 1 (
    1>&2 echo error: JH_VSCODE_PYTHON does not provide %JH_PYTHON_REQUIREMENT%: %JH_VSCODE_PYTHON%
    exit /b 8
)
set "JH_SELECTED_PYTHON=%JH_VSCODE_PYTHON%"

:run_path
"%JH_SELECTED_PYTHON%" "%JH_ENTRY_PY%" %*
exit /b %ERRORLEVEL%

:run_py
py -3 "%JH_ENTRY_PY%" %*
exit /b %ERRORLEVEL%

:run_python
python "%JH_ENTRY_PY%" %*
exit /b %ERRORLEVEL%
