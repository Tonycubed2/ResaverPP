@echo off
rem ReSaverHelper for New Vegas: a 32-bit build (Visual Studio generator, Win32)
if not exist build cmake --preset vs2022-win32 || exit /b 1
cmake --build build --config Release -- /nodeReuse:false || exit /b 1
