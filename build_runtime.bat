@echo off
rem Lifts extracted\arm9.bin and arm7.bin to C and builds build\boot.exe (needs cargo + clang).
cargo build --release -p armlift || exit /b 1
if not exist extracted\arm9.bin ( echo run ndsx first & exit /b 1 )
target\release\armlift.exe arm9 extracted\arm9.bin build\gen || exit /b 1
target\release\armlift.exe arm7 extracted\arm7.bin build\gen7 || exit /b 1
if not exist build\obj9 mkdir build\obj9
if not exist build\obj7 mkdir build\obj7
if not exist build\objc mkdir build\objc
pushd build\obj9 && clang -O1 -w -c -I ..\..\runtime -I ..\gen ..\..\runtime\arm9.c ..\gen\*.c || exit /b 1
popd
pushd build\obj7 && clang -O1 -w -c -DCPU7 -I ..\..\runtime -I ..\gen7 ..\..\runtime\arm7.c ..\gen7\*.c || exit /b 1
popd
pushd build\objc && clang -O1 -w -c -I ..\..\runtime ..\..\runtime\cpu.c ..\..\runtime\machine.c ..\..\runtime\render.c ..\..\runtime\gx.c ..\..\runtime\audio.c ..\..\runtime\boot.c || exit /b 1
popd
clang build\obj9\*.o build\obj7\*.o build\objc\*.o -o build\boot.exe || exit /b 1
echo built build\boot.exe
rem SDL3 front end (build\dbz.exe); set SDL3_DIR to the SDL3 VC dev package (contains include\ and lib\x64\)
if "%SDL3_DIR%"=="" set SDL3_DIR=%USERPROFILE%\source\SDL3\SDL3-3.4.22
if not exist "%SDL3_DIR%\include\SDL3\SDL.h" ( echo SDL3_DIR not found, skipping dbz.exe & exit /b 0 )
if not exist build\objf mkdir build\objf
pushd build\objf && clang -O1 -w -c -I ..\..\runtime -I "%SDL3_DIR%\include" ..\..\runtime\front.c ..\..\runtime\settings.c ..\..\runtime\menu_items.c ..\..\runtime\menu_win32.c || exit /b 1
popd
clang -mwindows build\obj9\*.o build\obj7\*.o build\objc\cpu.o build\objc\machine.o build\objc\render.o build\objc\gx.o build\objc\audio.o build\objf\*.o -L "%SDL3_DIR%\lib\x64" -lSDL3 -luser32 -lgdi32 -ldwmapi -lshell32 -o build\dbz.exe || exit /b 1
copy /y "%SDL3_DIR%\lib\x64\SDL3.dll" build\ >nul
echo built build\dbz.exe
