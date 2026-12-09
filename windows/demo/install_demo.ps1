# install_demo.ps1 -Role rx|tx : copy the demo to C:\mtl\demo\app, open port 8080,
# and make a desktop shortcut "MTL demo" (elevated, -AutoStart; rx also opens
# the dashboard in Edge). -Task also starts it at each boot (SYSTEM).
param([ValidateSet('rx', 'tx')][string]$Role = 'rx', [switch]$Task)
$ErrorActionPreference = 'Stop'
$dst = 'C:\mtl\demo\app'
New-Item -ItemType Directory -Force -Path $dst | Out-Null
Copy-Item -Recurse -Force (Join-Path $PSScriptRoot '*') $dst
$ps = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
$argline = "-NoProfile -ExecutionPolicy Bypass -File `"$dst\demo.ps1`" -Role $Role -AutoStart" + $(if ($Role -eq 'rx') { ' -Browser' } else { '' })
$lnk = Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'MTL demo.lnk'
$sh = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk)
$sh.TargetPath = $ps; $sh.Arguments = $argline; $sh.WorkingDirectory = $dst; $sh.Save()
# Run as administrator: byte 0x15 bit 0x20 of the .lnk.
$b = [IO.File]::ReadAllBytes($lnk); $b[0x15] = $b[0x15] -bor 0x20; [IO.File]::WriteAllBytes($lnk, $b)
& netsh.exe advfirewall firewall delete rule name="MTL demo 8080" | Out-Null
& netsh.exe advfirewall firewall add rule name="MTL demo 8080" dir=in action=allow protocol=TCP localport=8080 | Out-Null
if ($Task) {
    $a = New-ScheduledTaskAction -Execute $ps -Argument ($argline -replace ' -Browser', '')
    $t = New-ScheduledTaskTrigger -AtStartup
    $p = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -RunLevel Highest
    Register-ScheduledTask -TaskName "MTL demo $Role" -Action $a -Trigger $t -Principal $p -Force | Out-Null
}
"MTL demo ($Role) installed in $dst"
