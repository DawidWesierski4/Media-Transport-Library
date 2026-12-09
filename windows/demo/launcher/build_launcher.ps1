# build_launcher.ps1 : make the icon, compile "MTL Live Demo.exe" (csc of .NET Framework 4,
# part of Windows), and put the shortcut "MTL Live Demo" on the desktop of each user.
# Run elevated from C:\mtl\demo\app\launcher.
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
& (Join-Path $here 'make_icon.ps1') -Out $here
Copy-Item -Force (Join-Path $here 'favicon.png') (Join-Path $here '..\web\favicon.png')
@'
<?xml version="1.0" encoding="utf-8"?>
<assembly manifestVersion="1.0" xmlns="urn:schemas-microsoft-com:asm.v1">
  <assemblyIdentity version="1.0.0.0" name="MtlLiveDemo"/>
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v2">
    <security><requestedPrivileges><requestedExecutionLevel level="requireAdministrator" uiAccess="false"/></requestedPrivileges></security>
  </trustInfo>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings><dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true</dpiAware></windowsSettings>
  </application>
</assembly>
'@ | Set-Content -Encoding UTF8 (Join-Path $here 'app.manifest')
$csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
$exe = Join-Path $here 'MTL Live Demo.exe'
& $csc /nologo /target:winexe /optimize+ "/out:$exe" "/win32icon:$(Join-Path $here 'mtl.ico')" "/win32manifest:$(Join-Path $here 'app.manifest')" `
    /r:System.Windows.Forms.dll /r:System.Drawing.dll (Join-Path $here 'MtlLiveDemo.cs')
if ($LASTEXITCODE) { throw "csc failed ($LASTEXITCODE)" }
$desk = [Environment]::GetFolderPath('CommonDesktopDirectory')
Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $desk 'MTL dashboard.lnk')
$s = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path $desk 'MTL Live Demo.lnk'))
$s.TargetPath = $exe; $s.WorkingDirectory = $here; $s.IconLocation = "$exe,0"
$s.Description = 'MTL on Windows: 15 x UHD ST 2110 live demo'; $s.Save()
"built $exe; shortcut on $desk"
