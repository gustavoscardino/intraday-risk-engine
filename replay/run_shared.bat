@echo off
setlocal
call "%~dp0build.bat"
if errorlevel 1 exit /b 1
set "rcaviar_exe=%~dp0..\build\replay\realized_caviar.exe"
if exist "%~dp0..\build\replay\Release\realized_caviar.exe" set "rcaviar_exe=%~dp0..\build\replay\Release\realized_caviar.exe"
"%rcaviar_exe%" --data "%~dp0..\data\synthetic" --ticker XPET3 --out "%~dp0..\build\results\shared_synthetic_XPET3" %*
if errorlevel 1 exit /b 1
"%rcaviar_exe%" --data "%~dp0..\data\b3_real" --ticker PETR4 --out "%~dp0..\build\results\shared_b3_real_PETR4" %*
exit /b %errorlevel%
