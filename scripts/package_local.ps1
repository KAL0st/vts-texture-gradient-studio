param(
    [string]$CubismCoreDir = "",
    [string]$WebView2SdkDir = "",
    [switch]$OpenDistFolder
)

$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $RepoRoot

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  VTS Texture Gradient Studio - 本地一键编译与绿色打包工具" -ForegroundColor Cyan
Write-Host "  (只做本地编译打包，绝对不会修改 Git 或发布到 GitHub)" -ForegroundColor DarkGray
Write-Host "============================================================" -ForegroundColor Cyan

# 1. 读取版本号
$pluginJson = Get-Content (Join-Path $RepoRoot 'plugin.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$version = if ($pluginJson.version) { [string]$pluginJson.version } else { '1.1.0' }
Write-Host "[1/5] 当前版本: v$version"

# 2. 自动定位 Live2D Cubism Core SDK
$cubismCandidates = @()
if ($CubismCoreDir) { $cubismCandidates += $CubismCoreDir }
if ($env:CUBISM_CORE_DIR) { $cubismCandidates += $env:CUBISM_CORE_DIR }
$cubismCandidates += (Join-Path $RepoRoot 'third_party\CubismSdkForNative\Core')
$cubismCandidates += 'D:\新面捕工具\piylive\third_party\CubismSdkForNative\Core'

$cacheFile = Join-Path $RepoRoot 'build\CMakeCache.txt'
if (Test-Path $cacheFile) {
    $m = Select-String -Path $cacheFile -Pattern '^CUBISM_CORE_DIR:PATH=(.+)$' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($m) { $cubismCandidates += $m.Matches[0].Groups[1].Value.Trim() }
}

$resolvedCubism = $null
foreach ($c in $cubismCandidates) {
    if ($c -and (Test-Path (Join-Path $c 'include\Live2DCubismCore.h'))) {
        $resolvedCubism = (Resolve-Path $c).Path
        break
    }
}
if (-not $resolvedCubism) {
    throw "未找到 Live2D Cubism Core SDK！请把官方 CubismSdkForNative/Core 放到 third_party/CubismSdkForNative/Core，或通过 -CubismCoreDir 参数指定路径。"
}
Write-Host "[2/5] Live2D Cubism Core SDK: $resolvedCubism"

# 3. 检查可选的 WebView2 SDK
$wvCandidates = @()
if ($WebView2SdkDir) { $wvCandidates += $WebView2SdkDir }
if ($env:WEBVIEW2_SDK_DIR) { $wvCandidates += $env:WEBVIEW2_SDK_DIR }
$wvCandidates += (Join-Path $RepoRoot 'third_party\webview2')
$wvCandidates += (Join-Path $RepoRoot 'third_party\webview2\build\native')

$resolvedWv = $null
foreach ($w in $wvCandidates) {
    if ($w -and (Test-Path (Join-Path $w 'include\WebView2.h'))) {
        $resolvedWv = (Resolve-Path $w).Path
        break
    }
}
if ($resolvedWv) {
    Write-Host "[2/5] Edge WebView2 SDK: $resolvedWv (一体化桌面窗口模式)" -ForegroundColor Green
} else {
    Write-Host "[2/5] 未检测到 WebView2 SDK，将编译为经典桌面控制台 + 浏览器模式" -ForegroundColor Yellow
}

# 4. CMake 配置并编译 Release 正式版
Write-Host "[3/5] 正在使用 VS 2022 编译 Release 正式版..." -ForegroundColor Cyan
$cmakeArgs = @(
    '-S', $RepoRoot,
    '-B', (Join-Path $RepoRoot 'build'),
    '-A', 'x64',
    "-DCUBISM_CORE_DIR=$($resolvedCubism -replace '\\', '/')"
)
if ($resolvedWv) {
    $cmakeArgs += "-DWEBVIEW2_SDK_DIR=$($resolvedWv -replace '\\', '/')"
}
& cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake 配置失败 (exit $LASTEXITCODE)" }

& cmake --build (Join-Path $RepoRoot 'build') --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "Release 编译失败 (exit $LASTEXITCODE)" }

$exePath = Join-Path $RepoRoot 'build\Release\VtsTextureGradientStudio.exe'
if (-not (Test-Path $exePath)) { throw "未找到编译输出: $exePath" }

# 5. 整理绿色版目录 + 打包成 ZIP
Write-Host "[4/5] 正在整理绿色版文件夹与运行库..." -ForegroundColor Cyan
$distRoot = Join-Path $RepoRoot 'dist'
$pkgDir = Join-Path $distRoot 'VtsTextureGradientStudio'
$zipName = "VtsTextureGradientStudio-Windows-x64-v$version.zip"
$zipPath = Join-Path $distRoot $zipName

# 若之前试玩的程序仍在运行（或缩在系统托盘），先关闭以免覆盖报错
Get-Process -Name 'VtsTextureGradientStudio' -ErrorAction SilentlyContinue | ForEach-Object {
    try {
        if ($_.Path -and $_.Path.StartsWith($distRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
            Write-Host "      检测到旧试玩进程 (PID $($_.Id)) 仍在运行，正在关闭..." -ForegroundColor Yellow
            Stop-Process -Id $_.Id -Force
        }
    } catch {}
}
Start-Sleep -Milliseconds 300

if (Test-Path $pkgDir) { Remove-Item -Recurse -Force $pkgDir }
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
New-Item -ItemType Directory -Force -Path (Join-Path $pkgDir 'web') | Out-Null

Copy-Item $exePath $pkgDir
Copy-Item (Join-Path $RepoRoot 'web\index.html') (Join-Path $pkgDir 'web')
Copy-Item (Join-Path $RepoRoot 'plugin.json') $pkgDir
Copy-Item (Join-Path $RepoRoot 'README.md') $pkgDir
if (Test-Path (Join-Path $RepoRoot 'README_EN.md')) {
    Copy-Item (Join-Path $RepoRoot 'README_EN.md') $pkgDir
}
Copy-Item (Join-Path $RepoRoot 'LICENSE') $pkgDir
Copy-Item (Join-Path $RepoRoot 'THIRD_PARTY_NOTICES.md') $pkgDir

$wvDllBuilt = Join-Path $RepoRoot 'build\Release\WebView2Loader.dll'
if (Test-Path $wvDllBuilt) {
    Copy-Item $wvDllBuilt $pkgDir
}

# 复制 VC++ 2022 运行库 DLL（让没装运行库的电脑也能直接打开）
$crtCandidates = Get-ChildItem -Path 'C:\Program Files (x86)\Microsoft Visual Studio\2022','C:\Program Files\Microsoft Visual Studio\2022' -Filter 'msvcp140.dll' -Recurse -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match '\\x64\\Microsoft\.VC143\.CRT\\msvcp140\.dll$' -and $_.FullName -notmatch 'onecore' } |
    Sort-Object FullName -Descending
$crtDir = if ($crtCandidates) { $crtCandidates[0].DirectoryName } else { $null }
if ($crtDir) {
    foreach ($dll in @('msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll')) {
        $srcDll = Join-Path $crtDir $dll
        if (Test-Path $srcDll) { Copy-Item $srcDll $pkgDir }
    }
    Write-Host "      已打包 VC++ 2022 运行库 DLL: $crtDir" -ForegroundColor DarkGray
} else {
    Write-Warning "未在本机 Visual Studio 目录找到 VC++ 2022 运行库 DLL，压缩包将依赖目标电脑自带运行库。"
}

# 生成 启动插件.bat（不写死 --vts-port，让软件自动沿用你上次保存的 VTS 端口）
$batContent = "@echo off`r`ncd /d `"%~dp0`"`r`nstart `"`" `"%~dp0VtsTextureGradientStudio.exe`" --port 18088`r`n"
[System.IO.File]::WriteAllText((Join-Path $pkgDir '启动插件.bat'), $batContent, [System.Text.Encoding]::ASCII)

# 生成 使用说明.txt (UTF-8 with BOM + CRLF)
$guideContent = @"
====================================================================
  VTS Texture Gradient Studio v$version (Windows x64)
  VTube Studio 模型纹理集渐变映射插件（一体化独立绿色版）
====================================================================

【重要提示 / 使用前必读】
1. 修改纹理集的后果：
   本工具在点击「覆盖保存」或切换纹理集时会直接覆盖写入当前模型目录中的
   贴图 PNG 文件（例如 texture_00.png），属于破坏性磁盘操作。
2. 原画师/版权方授权：
   请务必确认您已征得模型【原画师 / 建模师 / 版权方】的明确同意，允许对模型
   纹理贴图进行二次修改；请勿在未经授权的情况下修改他人模型素材。
3. 强烈建议先备份源文件：
   操作前请先手动备份整个模型文件夹。本插件亦内置「一键备份原图」及
   「首次覆盖前自动备份至模型目录\piylive_texture_backup\」功能，可随时一键还原。

--------------------------------------------------------------------
【快速上手步骤（接入 VTube Studio）】
1. 启动 VTube Studio，打开右侧设置（齿轮图标）-> 开启「启动 API（默认端口 8001）」，
   并加载你的 Live2D 模型。
2. 双击运行「VtsTextureGradientStudio.exe」（或「启动插件.bat」）即可直接打开
   一体化桌面工作台（无需跳浏览器，内置系统托盘与底部控制台日志抽屉）。
3. 在 VTube Studio 弹出的插件授权确认窗口中点击「允许」，
   插件会自动识别并载入当前 VTS 模型的 .model3.json / .moc3 与纹理集。
   （若未能自动定位，点击顶部「手动选 .model3.json」即可）
4. 阅读并勾选 3 项使用前确认须知解锁纹理集编辑功能。
5. 选择目标 ArtMesh（支持在 VTS 画面点选、直接点击纹理集画布、按 Part 整组添加或搜索）。
6. 调整渐变色带、预设、混合模式、不透明度与边缘外扩/羽化（自动防邻接串色），
   支持点击「+ 保存当前配色」存为个人颜色预设，并可「按住对比原图」。
7. 点击「保存为纹理集预设」即可将调色结果存为可快捷键切换的独立方案；
   点击顶部「快捷键设置」可录制 Windows 全局快捷键或绑定 VTS 内部热键。
8. 点右上角关闭（或底部「缩进托盘」）即可缩进右下角系统托盘后台驻留，
   在 VTube Studio 中按快捷键即可一键无缝切换配色！

--------------------------------------------------------------------
【推荐技巧：零闪烁无缝热重载】
在 VTube Studio 当前模型的「热键设置」中，新建一个动作类型为
「重新加载纹理 (Reload Textures)」的热键（无需绑定任何键盘按键）。
插件检测到该热键后，保存与快捷键切换纹理时会自动调用它实现零闪烁无缝热重载；
若未添加该热键，插件会自动通过重载当前模型刷新贴图。

--------------------------------------------------------------------
【命令行参数（高级用法）】
VtsTextureGradientStudio.exe [--port 18088] [--vts-host 127.0.0.1] [--vts-port 8001] [--open-browser | --no-browser] [--minimized] [--classic-gui] [--no-gui] [--model path/to/model.model3.json]
"@ -replace "`r?`n", "`r`n"
[System.IO.File]::WriteAllText((Join-Path $pkgDir '使用说明.txt'), $guideContent, (New-Object System.Text.UTF8Encoding($true)))

# 生成英文版 USER_GUIDE_EN.txt
$guideEnContent = @"
====================================================================
  VTS Texture Gradient Studio v$version (Windows x64)
  Standalone Live2D Texture Atlas Gradient Map Plugin for VTube Studio
====================================================================

[IMPORTANT NOTICE — PLEASE READ BEFORE USE]
1. Overwrite Consequences:
   Saving or switching texture sets directly overwrites the texture atlas PNG
   files inside your active model folder (e.g., texture_00.png).
2. Artist / Copyright Consent:
   Make sure you have explicit permission from the model's original illustrator,
   rigger, or copyright holder before modifying its textures.
3. Back Up Source Files First:
   Keep a manual backup of your model folder before editing. This plugin also
   auto-backs up original textures into <modelDir>\piylive_texture_backup\
   before the first write and supports one-click restore anytime.

--------------------------------------------------------------------
[QUICK START GUIDE]
1. Launch VTube Studio -> Settings (Gear) -> enable "Start API" (default port
   8001; custom ports are supported and automatically remembered) and load your
   Live2D model.
2. Double-click "VtsTextureGradientStudio.exe" (or "启动插件.bat") to open the
   unified desktop studio window. Click "English" at the top-right to switch
   language, or click "User Guide" anytime for an interactive walkthrough.
3. Click "Allow" in VTube Studio's plugin authorization popup. Your active
   model (.model3.json / .moc3) and texture atlases will load automatically
   (or click "Open .model3.json" to browse manually).
4. Review and check all 3 pre-edit safety notices to unlock editing.
5. Select target ArtMeshes via VTube Studio avatar picking, left-clicking the
   atlas canvas, Part-group batch add, or searching the mesh list.
6. Choose built-in or custom gradient presets, drag color stops, pick from 7
   blend modes, tune neighbor-safe Edge Dilate / Feather, and "Hold to Compare".
   Click "+ Save Colors" to save reusable custom color presets (with JSON
   export/import).
7. Click "Save as Texture Set Preset" to save multiple switchable looks into
   <modelDir>\piylive_texture_presets\. Open "Hotkeys" to bind Windows global
   shortcuts (e.g., Ctrl+Alt+1 / F8 / Num1) or VTS native hotkeys.
8. Close the window (or click "To Tray") to run silently in the system tray
   and swap colors inside VTube Studio / games / OBS with a single keypress!
   Click "Console" (or the bottom bar) anytime to view live runtime logs.

--------------------------------------------------------------------
[RECOMMENDED: SMOOTH HOT-RELOAD WITHOUT FULL MODEL RELOAD]
In VTube Studio -> Settings -> Hotkey Settings (film icon) -> click "+" to add
a hotkey with action "Reload current model textures" (no key bind needed, just
keep it enabled). Then click "Sync Model" in this studio until the left status
turns green. Without this hotkey, the plugin falls back to reloading the whole
model (which briefly fades the model out and back in). Even with the hotkey,
VTS may briefly flicker when reloading large 4K/8K PNGs — this is normal.

--------------------------------------------------------------------
[COMMAND-LINE OPTIONS]
VtsTextureGradientStudio.exe [--port 18088] [--vts-host 127.0.0.1] [--vts-port 8001] [--open-browser | --no-browser] [--minimized] [--classic-gui] [--no-gui] [--devtools] [--model path/to/model.model3.json]
"@ -replace "`r?`n", "`r`n"
[System.IO.File]::WriteAllText((Join-Path $pkgDir 'USER_GUIDE_EN.txt'), $guideEnContent, (New-Object System.Text.UTF8Encoding($false)))

Write-Host "[5/5] 正在压缩绿色安装包..." -ForegroundColor Cyan
Add-Type -AssemblyName System.IO.Compression.FileSystem
$tempStage = Join-Path $distRoot '_zip_stage'
if (Test-Path $tempStage) { Remove-Item -Recurse -Force $tempStage }
New-Item -ItemType Directory -Force -Path $tempStage | Out-Null
Copy-Item -Recurse -Force $pkgDir $tempStage
[System.IO.Compression.ZipFile]::CreateFromDirectory($tempStage, $zipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)
Remove-Item -Recurse -Force $tempStage

$zipInfo = Get-Item $zipPath
$sha256 = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash

Write-Host ""
Write-Host "============================================================" -ForegroundColor Green
Write-Host "  本地打包完成！" -ForegroundColor Green
Write-Host "  可直接试玩目录 : $pkgDir" -ForegroundColor White
Write-Host "  绿色压缩包路径 : $zipPath" -ForegroundColor White
Write-Host ("  压缩包大小     : " + [Math]::Round($zipInfo.Length / 1KB, 1) + " KB (" + $zipInfo.Length + " bytes)") -ForegroundColor White
Write-Host "  SHA-256 校验码 : $sha256" -ForegroundColor Yellow
Write-Host "============================================================" -ForegroundColor Green

if ($OpenDistFolder) {
    Start-Process explorer.exe $distRoot
}
