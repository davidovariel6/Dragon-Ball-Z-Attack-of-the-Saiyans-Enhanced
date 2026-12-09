# Runs the uninstaller of the wizard test install without prompts and checks that everything is gone.
$env:DBZ_UNINSTALL_AUTO = 1
$d = "$env:TEMP\dbz-install-test"
$p = Start-Process powershell -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File',"$d\tools\uninstall.ps1" -PassThru -WindowStyle Hidden
if (-not $p.WaitForExit(60000)) { taskkill /PID $p.Id /T /F | Out-Null; 'TIMEOUT' }
Start-Sleep 6
'folder gone: ' + -not (Test-Path $d)
'desktop lnk: ' + (Test-Path ([Environment]::GetFolderPath('Desktop') + '\DBZ Enhanced.lnk'))
'startmenu: ' + (Test-Path ([Environment]::GetFolderPath('Programs') + '\DBZ Enhanced'))
'key: ' + (Test-Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\DBZ-Enhanced')
