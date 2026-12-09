# Removes Dragon Ball Z - Attack of the Saiyans Enhanced: shortcuts, the Add/Remove entry and the game folder (saves only if you agree).
$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Windows.Forms
$Dest = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$App = 'Dragon Ball Z - Attack of the Saiyans Enhanced'; $Short = 'DBZ Enhanced'
$Key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\DBZ-Enhanced'
function Ask($t, $b) { if ($env:DBZ_UNINSTALL_AUTO) { return 'Yes' }; return [System.Windows.Forms.MessageBox]::Show($t, $App, $b, 'Question') }
if ((Ask "Remove $App and its files from`n$Dest ?" 'YesNo') -ne 'Yes') { return }
$game = Join-Path $Dest 'game'
$keep = $false
if (Test-Path (Join-Path $game 'dbz.sav')) {
    $a = Ask "Keep your save file and settings? (They are copied to your Documents folder.)" 'YesNoCancel'
    if ($a -eq 'Cancel') { return }
    $keep = $a -eq 'Yes'
}
Get-Process dbz -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$game*" } | Stop-Process -Force
if ($keep) {
    $bk = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'DBZ-Enhanced-saves'; New-Item -ItemType Directory -Force -Path $bk | Out-Null
    foreach ($f in 'dbz.sav', 'settings.ini', 'controls.ini') { Copy-Item -LiteralPath (Join-Path $game $f) -Destination $bk -Force -ErrorAction SilentlyContinue }
    Copy-Item -LiteralPath (Join-Path $game 'screenshots') -Destination $bk -Recurse -Force -ErrorAction SilentlyContinue
}
Remove-Item -LiteralPath (Join-Path ([Environment]::GetFolderPath('Desktop')) "$Short.lnk") -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath (Join-Path ([Environment]::GetFolderPath('Programs')) $Short) -Recurse -Force -ErrorAction SilentlyContinue
Remove-Item -Path $Key -Recurse -Force -ErrorAction SilentlyContinue
# the folder this script lives in cannot delete itself while running: let a detached cmd do it
$cmd = "ping 127.0.0.1 -n 3 >nul & rmdir /s /q `"$Dest`""
Start-Process cmd.exe -ArgumentList '/c', $cmd -WindowStyle Hidden
if (-not $env:DBZ_UNINSTALL_AUTO) { [void][System.Windows.Forms.MessageBox]::Show("$App was removed.", $App, 'OK', 'Information') }
