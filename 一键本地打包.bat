@echo off
chcp 65001 >nul
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\package_local.ps1" -OpenDistFolder
if errorlevel 1 (
    echo.
    echo [错误] 打包过程中出现问题，请查看上方提示信息。
    pause
    exit /b 1
)
echo.
pause
