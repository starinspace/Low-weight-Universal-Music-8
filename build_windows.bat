@echo off
setlocal
cd /d "%~dp0"
where cmake >nul 2>nul || (echo Install CMake and Visual Studio 2022 Build Tools with C++. & pause & exit /b 1)
cmake -S . -B build -A x64 || goto fail
cmake --build build --config Release || goto fail
cmake --install build --config Release --prefix "%CD%\dist" || goto fail
echo Ready: dist\bin\lum8.exe
pause
exit /b 0
:fail
echo Build failed. See the error above.
pause
exit /b 1
