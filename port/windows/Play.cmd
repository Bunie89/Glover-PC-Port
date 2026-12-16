@echo off
setlocal
pushd "%~dp0" || exit /b 1
if not exist "baserom.us.z64" (
    echo Place your own Glover USA revision 0 dump beside Play.cmd as baserom.us.z64.
    echo See README.txt for details.
    pause
    popd
    exit /b 1
)
".\glover.exe" --rom "baserom.us.z64" --game --window
set "result=%errorlevel%"
if not "%result%"=="0" pause
popd
exit /b %result%
