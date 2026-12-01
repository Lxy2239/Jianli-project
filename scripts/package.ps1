<#
    package.ps1 —— ProTest 打包脚本（Qt6 / C++ / MinGW）

    用法：
        .\scripts\package.ps1
        .\scripts\package.ps1 -QtBin "H:\qt\6.12.0\mingw_64\bin" -OutDir dist

    八步：
        [1/8] 清空/重建输出目录
        [2/8] 拷 prot_app.exe 与自有 dll（prot_core.dll）
        [3/8] windeployqt 部署 Qt 依赖
        [4/8] 手拷 plugins\*.dll
        [5/8] 手拷 config\
        [6/8] 补 platforms\qoffscreen.dll
        [7/8] 关键文件校验
        [8/8] 压缩 zip

    注意：本文件必须存成 UTF-8 with BOM。Windows PowerShell 5.1 读无 BOM 的 UTF-8
    中文会按 GBK 解析，一个中文字节序列可能凑出 0x22（引号）或 0x60（反引号），
    导致字符串被提前截断、语法直接崩（"缺少终止符"）。改完脚本请重新存 BOM。
#>

[CmdletBinding()]
param(
    [string]$QtBin     = "",
    [string]$BuildDir  = "build",
    [string]$OutDir    = "dist",
    [string]$ZipName   = "ProTest-win64.zip"
)

# PowerShell 默认遇到错误继续执行。不设这一行，Copy-Item 失败了脚本还会往下跑，
# 最后"打包成功"但少文件。这一行是整个脚本可靠性的基础。
$ErrorActionPreference = "Stop"

# $PSScriptRoot 是 scripts\，往上一级就是项目根。这样脚本从任何当前目录调用都对。
$root = Split-Path -Parent $PSScriptRoot

function Resolve-QtBin {
    param([string]$explicit)
    if ($explicit) {
        $explicit = $explicit.TrimEnd([char[]]@('\', '/'))
        if (-not (Test-Path (Join-Path $explicit "windeployqt.exe"))) {
            throw "指定的 -QtBin 里没有 windeployqt.exe：$explicit"
        }
        return $explicit
    }
    # 本机 Qt 在 H:\qt，同事可能装在 C:\Qt；CI 用 QT_ROOT_DIR 传进来。
    $candidates = @()
    if ($env:QT_ROOT_DIR) { $candidates += (Join-Path $env:QT_ROOT_DIR "bin") }
    $candidates += @(
        "H:\qt\6.12.0\mingw_64\bin",
        "C:\Qt\6.7.2\mingw_64\bin"
    )
    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c "windeployqt.exe")) { return $c }
    }
    $tried = ($candidates | ForEach-Object { "    $_" }) -join "`n"
    throw ("找不到 windeployqt.exe，已尝试以下位置：`n" + $tried + "`n请用 -QtBin 指定 Qt 的 bin 目录（例如 -QtBin ""H:\qt\6.12.0\mingw_64\bin""）")
}

$qtBin  = Resolve-QtBin $QtBin
$qtRoot = Split-Path $qtBin -Parent
$binDir = Join-Path (Join-Path $root $BuildDir) "bin"
$dist   = Join-Path $root $OutDir

Write-Host "== ProTest 打包 ==" -ForegroundColor Cyan
Write-Host "  项目根：$root"
Write-Host "  Qt bin：$qtBin"
Write-Host "  构建出：$binDir"

if (-not (Test-Path (Join-Path $binDir "prot_app.exe"))) {
    throw "缺 exe：找不到 $binDir\prot_app.exe，请先构建 Release 版本（cmake -S . -B $BuildDir -DCMAKE_BUILD_TYPE=Release ...）"
}

# ---------------------------------------------------------------------------
# [1/8] 清空输出目录（带 5 次重试）
# ---------------------------------------------------------------------------
# 被占用的真实原因：刚双击过 dist\prot_app.exe、杀软在扫新 exe、资源管理器预览、
# OneDrive 正在上传。这些都不是"错误"，是"晚 500ms 就好了"。
Write-Host "[1/8] 清空/重建输出目录：$dist" -ForegroundColor Cyan
if (Test-Path $dist) {
    for ($attempt = 1; $attempt -le 5; $attempt++) {
        try {
            Remove-Item $dist -Recurse -Force -ErrorAction Stop
            break
        } catch {
            if ($attempt -eq 5) {
                throw "无法清空 $dist，可能仍有 prot_app.exe 在运行或文件被占用。请关闭程序后重试。原始错误：$($_.Exception.Message)"
            }
            Write-Warning "清理 $dist 失败（第 $attempt 次），500ms 后重试…"
            Start-Sleep -Milliseconds 500
        }
    }
}
New-Item -ItemType Directory -Path $dist -Force | Out-Null

# ---------------------------------------------------------------------------
# [2/8] 拷自有产物
# ---------------------------------------------------------------------------
# 明确写出需要的文件，不用 *.dll 通配：bin\ 里还可能有 mingw 运行时 dll 和测试
# 可执行文件，无脑通配会把不该带的东西带出去。
Write-Host "[2/8] 拷贝自有产物：prot_app.exe、prot_core.dll" -ForegroundColor Cyan
Copy-Item (Join-Path $binDir "prot_app.exe") $dist
if (-not (Test-Path (Join-Path $binDir "prot_core.dll"))) {
    throw "缺 dll：找不到 $binDir\prot_core.dll（prot_core 没构建？）"
}
Copy-Item (Join-Path $binDir "prot_core.dll") $dist

# ---------------------------------------------------------------------------
# [3/8] windeployqt
# ---------------------------------------------------------------------------
# 反引号后绝对不能有空格，否则续行失效。
# --release 必须写：不写它按 exe 推断，混合构建（Debug exe + Release Qt）会拷错。
Write-Host "[3/8] windeployqt 部署 Qt 依赖" -ForegroundColor Cyan
& (Join-Path $qtBin "windeployqt.exe") `
    --release --compiler-runtime --no-translations --no-opengl-sw `
    --dir $dist (Join-Path $dist "prot_app.exe")
if ($LASTEXITCODE -ne 0) { throw "windeployqt 返回非 0（退出码 $LASTEXITCODE），Qt 依赖没部署成功" }

# ---------------------------------------------------------------------------
# [4/8] 手拷 plugins\*.dll
# ---------------------------------------------------------------------------
# windeployqt 只认 Qt 自己的库，不知道 plugins\*.dll 是我们的测试项插件。
# 漏了它程序能开、日志写"插件加载完成：0 个"，最难查。
# -Filter *.dll 只拷 dll：plugins\ 里可能还有 .pdb / .exp，都不该进发布包。
Write-Host "[4/8] 手拷自有插件 plugins\*.dll" -ForegroundColor Cyan
$pluginSrc = Join-Path $binDir "plugins"
$pluginDst = Join-Path $dist "plugins"
if (-not (Test-Path $pluginSrc)) { throw "缺插件：$pluginSrc 目录不存在" }
New-Item -ItemType Directory -Path $pluginDst -Force | Out-Null
Get-ChildItem $pluginSrc -Filter *.dll | Copy-Item -Destination $pluginDst
if (-not (Get-ChildItem $pluginDst -Filter *.dll -ErrorAction SilentlyContinue)) {
    throw "缺插件：$pluginSrc 下没有任何 *.dll（voltage/current/comm 没构建？）"
}

# ---------------------------------------------------------------------------
# [5/8] 手拷 config\
# ---------------------------------------------------------------------------
# 必须 -Recurse：里面有 traces\*.ptlog，少了它 testplan_replay.json 在 configFilesExist
# 那一层就失败。
Write-Host "[5/8] 手拷配置 config\" -ForegroundColor Cyan
$cfgSrc = Join-Path $root "config"
if (-not (Test-Path $cfgSrc)) { throw "缺配置：$cfgSrc 目录不存在" }
Copy-Item $cfgSrc (Join-Path $dist "config") -Recurse

# ---------------------------------------------------------------------------
# [6/8] 补 platforms\qoffscreen.dll
# ---------------------------------------------------------------------------
# windeployqt 只带 qwindows.dll。工控机没接显示器、CI runner 没有图形环境、
# 想用 --self-test 自检，这三种场景都要 -platform offscreen，必须手补。
Write-Host "[6/8] 补 platforms\qoffscreen.dll" -ForegroundColor Cyan
$offscreen = Join-Path $qtRoot "plugins\platforms\qoffscreen.dll"
$offscreenDeployed = $false
if (Test-Path $offscreen) {
    $platformDst = Join-Path $dist "platforms"
    if (-not (Test-Path $platformDst)) { New-Item -ItemType Directory -Path $platformDst -Force | Out-Null }
    Copy-Item $offscreen $platformDst -Force
    $offscreenDeployed = $true
} else {
    # 有些 Qt 安装确实没编 offscreen，这里不在目录结构上硬失败，只警告。
    Write-Warning "缺 qoffscreen：$offscreen 不存在（该 Qt 安装没编 offscreen 平台插件），-platform offscreen 自检将不可用"
}

# ---------------------------------------------------------------------------
# [7/8] 关键文件校验
# ---------------------------------------------------------------------------
# 这一步是整个脚本最值钱的地方：把"客户现场发现双击没反应"变成"打包时红一行字"。
Write-Host "[7/8] 关键文件校验" -ForegroundColor Cyan
$must = @(
    "prot_app.exe",
    "prot_core.dll",
    "plugins\voltage.dll",
    "plugins\current.dll",
    "plugins\comm.dll",
    "platforms\qwindows.dll",
    "sqldrivers\qsqlite.dll",
    "config\testplan.json"
)
if ($offscreenDeployed) { $must += "platforms\qoffscreen.dll" }

$missing = @()
foreach ($m in $must) {
    $p = Join-Path $dist $m
    if (-not (Test-Path $p)) { $missing += $m }
}
if ($missing.Count -gt 0) {
    Write-Host "  缺少以下关键文件：" -ForegroundColor Red
    foreach ($m in $missing) { Write-Host "    - $m" -ForegroundColor Red }
    throw "打包缺少关键文件（$($missing.Count) 个）：$($missing -join ", ")"
}
Write-Host "  校验通过：$($must.Count) 个关键文件都在" -ForegroundColor Green

# ---------------------------------------------------------------------------
# [8/8] 压缩 + 汇报
# ---------------------------------------------------------------------------
Write-Host "[8/8] 压缩 zip" -ForegroundColor Cyan
$zip = Join-Path $root $ZipName
if (Test-Path $zip) { Remove-Item $zip -Force }
# 用 (Join-Path $dist "*") 而不是 $dist：用 $dist 会把 dist 目录名本身包进去，
# 解压出一层 dist\。用 * 才是"包里的内容是 dist 里的内容"。
Compress-Archive -Path (Join-Path $dist "*") -DestinationPath $zip

$sizeMb = [math]::Round((Get-ChildItem $dist -Recurse -File | Measure-Object Length -Sum).Sum / 1MB, 1)
Write-Host "== 完成 ==" -ForegroundColor Green
Write-Host "  目录：$dist"
Write-Host "  压缩：$zip （解压后约 $sizeMb MB）"
Write-Host "  验证：把 $OutDir 拷到没装 Qt 的机器上双击 prot_app.exe"
Write-Host "  自检：无桌面环境用 prot_app.exe -platform offscreen --self-test --plan config\testplan_all.json"
