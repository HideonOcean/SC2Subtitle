@echo off
rem Build SC2Subtitle.asi (Win32) from ..\src with MinGW-w64 (GCC C++17) + MinHook.
rem
rem Usage:
rem   set MINHOOK_DIR=<path to MinHook source>   (default: ..\MinHook)
rem   set MINGW_BIN=<MinGW bin directory>        (default: gcc/g++ from PATH)
rem   tools\build_asi.bat
setlocal
set HERE=%~dp0
set REPO=%HERE%..
if "%MINHOOK_DIR%"=="" set MINHOOK_DIR=%REPO%\..\MinHook
if not "%MINGW_BIN%"=="" set PATH=%MINGW_BIN%;%PATH%
set MH=%MINHOOK_DIR%
set SRC=%REPO%\src
set OBJ=%REPO%\build\obj
if not exist "%OBJ%" mkdir "%OBJ%"

gcc -O2 -c -DWIN32 -D_WIN32 -I"%MH%\include" -I"%MH%\src" -I"%MH%\src\hde" -o "%OBJ%\buffer.o" "%MH%\src\buffer.c"
if errorlevel 1 exit /b 1
gcc -O2 -c -DWIN32 -D_WIN32 -I"%MH%\include" -I"%MH%\src" -I"%MH%\src\hde" -o "%OBJ%\hook.o" "%MH%\src\hook.c"
if errorlevel 1 exit /b 1
gcc -O2 -c -DWIN32 -D_WIN32 -I"%MH%\include" -I"%MH%\src" -I"%MH%\src\hde" -o "%OBJ%\trampoline.o" "%MH%\src\trampoline.c"
if errorlevel 1 exit /b 1
gcc -O2 -c -DWIN32 -D_WIN32 -I"%MH%\include" -I"%MH%\src" -I"%MH%\src\hde" -o "%OBJ%\hde32.o" "%MH%\src\hde\hde32.c"
if errorlevel 1 exit /b 1
gcc -O2 -c -DWIN32 -D_WIN32 -I"%MH%\include" -I"%MH%\src" -I"%MH%\src\hde" -o "%OBJ%\hde64.o" "%MH%\src\hde\hde64.c"
if errorlevel 1 exit /b 1

g++ -O2 -std=c++17 -c -DWIN32 -D_WIN32 -I"%SRC%" -o "%OBJ%\core_log.o" "%SRC%\core\log.cpp"
if errorlevel 1 exit /b 1
g++ -O2 -std=c++17 -c -DWIN32 -D_WIN32 -I"%SRC%" -I"%MH%\include" -o "%OBJ%\core_crash.o" "%SRC%\core\crash.cpp"
if errorlevel 1 exit /b 1
g++ -O2 -std=c++17 -c -DWIN32 -D_WIN32 -I"%MH%\include" -I"%SRC%" -o "%OBJ%\asi.o" "%SRC%\asi.cpp"
if errorlevel 1 exit /b 1

g++ -shared -o "%REPO%\SC2Subtitle.asi" "%OBJ%\asi.o" "%OBJ%\core_log.o" "%OBJ%\core_crash.o" "%OBJ%\buffer.o" "%OBJ%\hook.o" "%OBJ%\trampoline.o" "%OBJ%\hde32.o" "%OBJ%\hde64.o" -static -static-libgcc -static-libstdc++ -Wl,--enable-stdcall-fixup -lgdi32 -luser32
if errorlevel 1 exit /b 1
echo BUILD_OK
endlocal
