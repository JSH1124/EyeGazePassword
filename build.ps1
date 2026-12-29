# 统一构建脚本
#
# 做三件事：
#   1) 清理环境变量里"大小写重复"的代理变量
#      —— 否则 msbuild 启动 CL.exe 时会崩：MSB6001 已添加项，字典中的关键字 HTTP_PROXY
#      （本机实测到的坑；代理值仍会按规范大写形式还原，不影响上网）
#   2) 自动定位 MSBuild（vswhere 优先，其次常见路径），不写死安装路径
#   3) 编译指定配置，并提示产物位置
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File build.ps1
#   powershell -ExecutionPolicy Bypass -File build.ps1 -Config Release
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Debug',
    # 额外传给 msbuild 的属性，如 -p:OpenCVDir=D:\opencv\build
    [string[]]$ExtraProps = @()
)

$ErrorActionPreference = 'Stop'

# ---------- 1) 清理大小写重复的环境变量 ----------
$proxyNames = @('HTTP_PROXY', 'HTTPS_PROXY', 'NO_PROXY', 'ALL_PROXY')
$saved = @{}
foreach ($n in $proxyNames) {
    $v = [System.Environment]::GetEnvironmentVariable($n)
    if ($v) { $saved[$n] = $v }
}
foreach ($n in $proxyNames) {
    foreach ($x in @($n, $n.ToLower())) {
        try { [System.Environment]::SetEnvironmentVariable($x, $null) } catch { }
    }
}
foreach ($k in $saved.Keys) {
    [System.Environment]::SetEnvironmentVariable($k, $saved[$k])
}

# ---------- 2) 自动定位 MSBuild ----------
$msb = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $found = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild `
                        -find 'MSBuild\**\Bin\MSBuild.exe' 2>$null | Select-Object -First 1
    if ($found -and (Test-Path $found)) { $msb = $found }
}
if (-not $msb) {
    $cands = @(
        'C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe',
        'C:\Program Files\Microsoft Visual Studio\2026\Community\MSBuild\Current\Bin\MSBuild.exe'
    )
    foreach ($c in $cands) { if (Test-Path $c) { $msb = $c; break } }
}
if (-not $msb) {
    Write-Error @'
找不到 MSBuild.exe。
请安装 Visual Studio 2022/2026（勾选「使用 C++ 的桌面开发」），
或者用 Developer Command Prompt 直接运行：
    msbuild EyeGazePassword.sln -p:Configuration=Debug -p:Platform=x64
'@
    exit 1
}

# ---------- 3) 编译 ----------
$sln = Join-Path $PSScriptRoot 'EyeGazePassword.sln'
if (-not (Test-Path $sln)) { Write-Error "solution not found: $sln"; exit 1 }

Write-Host "MSBuild : $msb"        -ForegroundColor DarkGray
Write-Host "=== build $Config|x64 ===" -ForegroundColor Cyan

$args = @($sln, "-p:Configuration=$Config", '-p:Platform=x64', '-v:minimal', '-nologo')
foreach ($p in $ExtraProps) { $args += $p }

& $msb @args
$rc = $LASTEXITCODE

if ($rc -eq 0) {
    $exe = Join-Path $PSScriptRoot "x64\$Config\EyeGazePassword.exe"
    Write-Host "=== BUILD OK ===" -ForegroundColor Green
    if (Test-Path $exe) {
        Write-Host "产物: $exe" -ForegroundColor Green
        Write-Host "运行: $exe --password-mode       (演示密码 1234)" -ForegroundColor Green
        Write-Host "自检: $exe --simulate --password-mode --frames 300" -ForegroundColor Green
    }
} else {
    Write-Host "=== BUILD FAILED rc=$rc ===" -ForegroundColor Red
    Write-Host "常见原因：" -ForegroundColor Yellow
    Write-Host "  LNK2019 opencv_world4xxx -> 平台没选 x64，或 OpenCV 版本不匹配" -ForegroundColor Yellow
    Write-Host "  找不到 opencv 头文件      -> 设置 OPENCV_DIR，或加 -ExtraProps '-p:OpenCVDir=D:\opencv\build'" -ForegroundColor Yellow
    Write-Host "  MSB8020 找不到 v1xx 工具集 -> VS 版本与工具集不匹配，详见 README_BUILD.md" -ForegroundColor Yellow
}
exit $rc
