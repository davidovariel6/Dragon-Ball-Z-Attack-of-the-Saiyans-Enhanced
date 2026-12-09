@echo off
rem Lifts extracted\arm9.bin and arm7.bin to C and builds build\dbz.exe (and dev\bin\boot.exe, the headless test harness, when dev\boot.c exists; build\ holds only the game: dbz.exe + SDL3.dll). Needs cargo + clang.
cd /d "%~dp0.."
set INC=-I src\core -I src\app
cargo build --release -p armlift || exit /b 1
if not exist extracted\arm9.bin ( echo run ndsx first & exit /b 1 )
target\release\armlift.exe arm9 extracted\arm9.bin build\gen || exit /b 1
target\release\armlift.exe arm7 extracted\arm7.bin build\gen7 || exit /b 1
if not exist build\obj9 mkdir build\obj9
if not exist build\obj7 mkdir build\obj7
if not exist build\objc mkdir build\objc
pushd build\obj9 && clang -O1 -w -c -I ..\..\src\core -I ..\gen ..\..\src\core\arm9.c ..\gen\*.c || exit /b 1
popd
pushd build\obj7 && clang -O1 -w -c -DCPU7 -I ..\..\src\core -I ..\gen7 ..\..\src\core\arm7.c ..\gen7\*.c || exit /b 1
popd
pushd build\objc && clang -O1 -w -c -I ..\..\src\core ..\..\src\core\cpu.c ..\..\src\core\machine.c ..\..\src\core\render.c ..\..\src\core\gx.c ..\..\src\core\audio.c || exit /b 1
popd
rem headless test harness (development only, not part of the repository)
if exist dev\boot.c (
  if not exist dev\bin mkdir dev\bin
  clang -O1 -w -c -I src\core -I src\app dev\boot.c -o dev\bin\boot.o || exit /b 1
  clang -O1 -w -c -I src\core -I src\app src\app\cheats.c -o dev\bin\cheats.o || exit /b 1
  clang build\obj9\*.o build\obj7\*.o build\objc\*.o dev\bin\boot.o dev\bin\cheats.o -o dev\bin\boot.exe || exit /b 1
  echo built dev\bin\boot.exe
)
rem SDL3 front end; SDL3_DIR is the SDL3 VC dev package (contains include\ and lib\x64\)
if "%SDL3_DIR%"=="" set SDL3_DIR=%CD%\deps\sdl3\SDL3-3.4.22
if not exist "%SDL3_DIR%\include\SDL3\SDL.h" set SDL3_DIR=%USERPROFILE%\source\SDL3\SDL3-3.4.22
if not exist "%SDL3_DIR%\include\SDL3\SDL.h" ( echo SDL3_DIR not found, skipping dbz.exe & exit /b 0 )
if not exist build\objf mkdir build\objf
pushd build\objf && clang -O1 -w -c -I ..\..\src\core -I ..\..\src\app -I "%SDL3_DIR%\include" ..\..\src\app\front.c ..\..\src\app\settings.c ..\..\src\app\menu_items.c ..\..\src\app\menu_win32.c ..\..\src\app\cheats.c || exit /b 1
popd
set RES=
if exist extracted\icon.ico (
  > build\app.rc echo 1 ICON "..\\extracted\\icon.ico"
  pushd build && llvm-rc /FO app.res app.rc && popd && set RES=build\app.res
)
clang -Xlinker /SUBSYSTEM:WINDOWS -Xlinker /ENTRY:mainCRTStartup build\obj9\*.o build\obj7\*.o build\objc\cpu.o build\objc\machine.o build\objc\render.o build\objc\gx.o build\objc\audio.o build\objf\*.o %RES% -L "%SDL3_DIR%\lib\x64" -lSDL3 -luser32 -lgdi32 -ldwmapi -lshell32 -lcomdlg32 -o build\dbz.exe || exit /b 1
copy /y "%SDL3_DIR%\lib\x64\SDL3.dll" build\ >nul
echo built build\dbz.exe
