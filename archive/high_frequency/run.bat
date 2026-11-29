@echo off
setlocal
cmake -S "%~dp0." -B "%~dp0build" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 exit /b 1
cmake --build "%~dp0build" --config Release --target high_frequency_replay --parallel
if errorlevel 1 exit /b 1
set "replay=%~dp0build\high_frequency_replay.exe"
if exist "%~dp0build\Release\high_frequency_replay.exe" set "replay=%~dp0build\Release\high_frequency_replay.exe"
"%replay%" --out "%~dp0build\results" %*
exit /b %errorlevel%
