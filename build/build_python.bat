@echo off
setlocal
cd /d "%~dp0"

python -m nuitka --onefile --windows-console-mode=disable --enable-plugins=tk-inter --experimental=force-accept-windows-gcc --assume-yes-for-downloads --output-dir="..\dist" --output-filename=AutoClickerPython.exe "..\autoclicker.py"
if errorlevel 1 exit /b %errorlevel%

echo Build complete: dist\AutoClickerPython.exe
endlocal
