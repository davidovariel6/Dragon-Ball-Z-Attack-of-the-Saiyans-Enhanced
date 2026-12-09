@echo off
rem Double-click this to install the game: a window walks you through it (your ROM, the folder, shortcuts), then builds the game from your ROM.
cd /d "%~dp0"
start "" powershell.exe -NoProfile -ExecutionPolicy Bypass -STA -WindowStyle Hidden -File "%~dp0tools\setup-wizard.ps1"
