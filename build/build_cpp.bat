@echo off
setlocal
cd /d "%~dp0"

if not exist "..\dist" mkdir "..\dist"
g++ -std=c++17 -municode "..\autoclicker.cpp" -o "..\dist\AutoClickerCPP.exe" -lcomctl32 -luser32 -lgdi32
if errorlevel 1 exit /b %errorlevel%

echo Build complete: dist\AutoClickerCPP.exe
endlocal
