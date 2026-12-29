# 启动 EyeGazePassword 的推荐方式
#   目的：不要出现那个黑色的 cmd 控制台窗口（用户会误以为那是程序窗口）
#   做法：用 start /min 把承载日志的 cmd 最小化，桌面上只剩 OpenCV 的图像窗口
param(
    [string]$AppArgs = "--password-mode"
)

$proj = Split-Path -Parent $MyInvocation.MyCommand.Path
$exe  = Join-Path $proj 'x64\Debug\EyeGazePassword.exe'
if (-not (Test-Path $exe)) { Write-Error "not found: $exe"; exit 1 }

$log = Join-Path $env:TEMP 'eyepassword_run.log'
if (Test-Path $log) { Remove-Item $log -Force }

$inner = "cd /d `"$proj\x64\Debug`" && EyeGazePassword.exe $AppArgs > `"$log`" 2>&1"
Start-Process -FilePath 'cmd.exe' -ArgumentList @('/c', 'start', '/min', 'cmd.exe', '/c', $inner) -WindowStyle Minimized
Write-Host "已启动（控制台已最小化）。日志: $log"
