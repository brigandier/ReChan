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

echo Fetching the integration branch without changing the current checkout...
git -C "%SOURCE%" fetch --no-tags origin "refs/heads/%BRANCH%:refs/remotes/origin/%BRANCH%"
if errorlevel 1 goto :failed

if exist "%REVIEW%" goto :existing

echo Preparing an isolated worktree...
rem A missing review directory may still have a stale registration in the repository.
rem Force is restricted to this absent review path; locked worktrees remain protected.
git -C "%SOURCE%" worktree add --force --detach "%REVIEW%" "refs/remotes/origin/%BRANCH%"
if errorlevel 1 goto :failed
goto :build

:existing
echo Reusing the existing integration worktree...
for /f "delims=" %%C in ('git -C "%SOURCE%" rev-parse --path-format=absolute --git-common-dir 2^>nul') do set "COMMON_SOURCE=%%C"
for /f "delims=" %%C in ('git -C "%REVIEW%" rev-parse --path-format=absolute --git-common-dir 2^>nul') do set "COMMON_REVIEW=%%C"
if not defined COMMON_SOURCE goto :failed
if not defined COMMON_REVIEW goto :failed
if /I not "%COMMON_SOURCE%"=="%COMMON_REVIEW%" (
    echo The existing review directory does not belong to the original repository.
    goto :failed
)

set "DIRTY="
for /f "delims=" %%D in ('git -C "%REVIEW%" status --porcelain 2^>nul') do set "DIRTY=1"
if defined DIRTY (
    echo There are local changes in the review directory. Nothing was overwritten.
    goto :failed
)

git -C "%REVIEW%" switch --detach --quiet "refs/remotes/origin/%BRANCH%"
if errorlevel 1 goto :failed

:build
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
echo The build procedure stopped. Review the error above before retrying.
echo The original project checkout was not modified.
pause
exit /b 1
