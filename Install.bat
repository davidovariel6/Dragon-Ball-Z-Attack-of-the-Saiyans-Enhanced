@echo off
rem Double-click this to install the game: a window walks you through it (your ROM, the folder, shortcuts), then builds the game from your ROM.
rem The installer and everything it starts run without any console window (installer\launch-hidden.vbs).
cd /d "%~dp0"
start "" wscript.exe "%~dp0installer\launch-hidden.vbs" "%~dp0installer\setup-wizard.ps1" sta
