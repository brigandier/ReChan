@echo off
setlocal EnableExtensions DisableDelayedExpansion

set "SOURCE=E:\Projetos\ReChan"
if exist "%~dp0.git" set "SOURCE=%~dp0"
set "REVIEW=E:\Projetos\ReChan-v103-review"
set "BRANCH=integration/upstream-v1.0.3"

where git >nul 2>&1
if errorlevel 1 (
    echo Git was not found in PATH.
    goto :failed
)

if not exist "%SOURCE%\.git" (
    echo The original repository was not found: "%SOURCE%"
    goto :failed
)

for /f "delims=" %%U in ('git -C "%SOURCE%" remote get-url origin 2^>nul') do set "REMOTE_URL=%%U"
if not defined REMOTE_URL (
    echo Git remote "origin" was not found.
    goto :failed
)

echo(%REMOTE_URL% | findstr /I /C:"brigandier/ReChan" >nul
if errorlevel 1 (
    echo This script requires origin to point to brigandier/ReChan.
    echo Current origin: %REMOTE_URL%
    goto :failed
)

if exist "%REVIEW%" (
    echo The integration worktree already exists: "%REVIEW%"
    echo The existing directory was not modified. Review or remove it manually.
    goto :failed
)

echo Fetching the integration branch without changing the current checkout...
git -C "%SOURCE%" fetch --no-tags origin "refs/heads/%BRANCH%:refs/remotes/origin/%BRANCH%"
if errorlevel 1 goto :failed

echo Preparing an isolated worktree...
git -C "%SOURCE%" worktree add --detach "%REVIEW%" "refs/remotes/origin/%BRANCH%"
if errorlevel 1 goto :failed

if not exist "%REVIEW%\scripts\build-integration-win64.ps1" (
    echo The integration build script is missing from the worktree.
    goto :failed
)

echo Building the experimental integration...
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%REVIEW%\scripts\build-integration-win64.ps1" %*
if errorlevel 1 goto :failed

echo.
echo Build completed. Experimental package:
echo "%REVIEW%\shipping\rechan-win64-experimental.zip"
echo Original checkout: "%SOURCE%"
echo.
pause
exit /b 0

:failed
echo.
echo The build procedure stopped. Existing project files were not overwritten.
echo Review the message above before retrying.
pause
exit /b 1
