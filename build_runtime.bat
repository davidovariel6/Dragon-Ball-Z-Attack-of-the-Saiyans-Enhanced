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
pushd build\objc && clang -O1 -w -c -I ..\..\runtime ..\..\runtime\cpu.c ..\..\runtime\machine.c ..\..\runtime\render.c ..\..\runtime\boot.c || exit /b 1
popd
clang build\obj9\*.o build\obj7\*.o build\objc\*.o -o build\boot.exe || exit /b 1
echo built build\boot.exe
