' Starts a PowerShell script without any console window flashing up (a .bat or a shortcut to powershell.exe always shows one for a moment).
' usage: wscript launch-hidden.vbs <script.ps1> [sta]
Set sh = CreateObject("WScript.Shell")
Set fso = CreateObject("Scripting.FileSystemObject")
If WScript.Arguments.Count < 1 Then WScript.Quit 2
script = fso.GetAbsolutePathName(WScript.Arguments(0))
mode = ""
If WScript.Arguments.Count > 1 Then mode = "-STA "
sh.CurrentDirectory = fso.GetParentFolderName(fso.GetParentFolderName(script))
sh.Run "powershell.exe -NoProfile -ExecutionPolicy Bypass " & mode & "-WindowStyle Hidden -File """ & script & """", 0, False
