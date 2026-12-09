# Mouse-free test of the setup wizard: it clicks through itself (DBZ_SETUP_AUTO), installs into %TEMP%\dbz-install-test,
# reports per page in %TEMP%\dbz-wiz-report (with screenshots), and is killed after 15 minutes. Run: powershell -File tests\wizard-test.ps1
$repo = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$rep = "$env:TEMP\dbz-wiz-report"; $dest = "$env:TEMP\dbz-install-test"
Remove-Item $rep, $dest -Recurse -Force -ErrorAction SilentlyContinue
$env:DBZ_SETUP_AUTO = $rep; $env:DBZ_SETUP_ROM = "$repo\rom\Dragon Ball Z - Attack of the Saiyans (EU).nds"; $env:DBZ_SETUP_DIR = $dest
$ps = "$env:windir\System32\WindowsPowerShell\v1.0\powershell.exe"
$p = Start-Process $ps -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-STA','-File',"$repo\tools\setup-wizard.ps1" -PassThru -WindowStyle Hidden
if (-not $p.WaitForExit(900000)) { "TIMEOUT: killing wizard"; & taskkill.exe /PID $p.Id /T /F | Out-Null }
"--- report"; Get-Content "$rep\report.txt" -ErrorAction SilentlyContinue
"--- game folder"; Get-ChildItem "$dest\game" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name
"desktop lnk: " + (Test-Path "$([Environment]::GetFolderPath('Desktop'))\DBZ Enhanced.lnk")
"startmenu: " + (Test-Path "$([Environment]::GetFolderPath('Programs'))\DBZ Enhanced")
"uninstall key: " + (Test-Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\DBZ-Enhanced')
