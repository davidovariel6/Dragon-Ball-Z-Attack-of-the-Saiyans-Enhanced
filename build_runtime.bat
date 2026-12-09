@echo off
rem Generates the lifted C from extracted\arm9.bin and builds build\boot.exe (needs cargo + clang).
cargo build --release -p armlift || exit /b 1
if not exist extracted\arm9.bin ( echo run ndsx first & exit /b 1 )
target\release\armlift.exe extracted\arm9.bin build\gen || exit /b 1
clang -O1 -w -I runtime -I build\gen runtime\rt_core.c runtime\boot.c build\gen\*.c -o build\boot.exe || exit /b 1
echo built build\boot.exe
