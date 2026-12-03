@echo off
setlocal
cd /d "%~dp0"

g++ -std=c++17 -municode .\autoclicker.cpp -o ./build/AutoClickerCPP.exe -lcomctl32 -luser32 -lgdi32
if errorlevel 1 exit /b %errorlevel%

echo Build complete: ./build/AutoClickerCPP.exe
endlocal
