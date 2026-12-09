# launch_demo.ps1 -Role rx|tx [-Extra '-AutoStart'] : (re)start demo.ps1 detached (WMI), log C:\mtl\demo\server-<role>.log
param([ValidateSet('rx', 'tx')][string]$Role = 'rx', [string]$Extra = '')
Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" | Where-Object { $_.CommandLine -like '*\demo.ps1*-Role*' -and $_.ProcessId -ne $PID } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force }
Get-Process ffmpeg -ErrorAction SilentlyContinue | Stop-Process -Force
$log = "C:\mtl\demo\server-$Role.log"
$cmd = "cmd.exe /d /c powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\mtl\demo\app\demo.ps1 -Role $Role $Extra > $log 2>&1"
$r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = $cmd; CurrentDirectory = 'C:\mtl\demo\app' }
"rc $($r.ReturnValue) pid $($r.ProcessId)"
