@echo off
rem Updates the project (git pull when this is a git checkout) and builds the game again from the ROM that is already in the rom folder.
cd /d "%~dp0"
if exist .git ( git pull --ff-only || echo git pull failed, building with the files you have )
if not exist rom\game.nds ( echo There is no rom\game.nds: run Install.bat first. & pause & exit /b 1 )
powershell -NoProfile -ExecutionPolicy Bypass -File installer\prepare.ps1 -Rom "%~dp0rom\game.nds"
if errorlevel 1 ( echo The update failed. & pause & exit /b 1 )
echo Done: the game in game\ is up to date.
pause
