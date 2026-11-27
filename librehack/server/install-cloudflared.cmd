@echo off
setlocal
cd /d "%~dp0"
if not exist ".tools" mkdir ".tools"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$ProgressPreference='SilentlyContinue'; Invoke-WebRequest -UseBasicParsing -Uri 'https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-windows-amd64.exe' -OutFile '.tools/cloudflared.exe'; & '.tools/cloudflared.exe' --version"
if errorlevel 1 (
    echo Could not download cloudflared from the official Cloudflare release link.
    pause
    exit /b 1
)
echo cloudflared is ready. Run share-chat.cmd to start a temporary bearer-key-protected link.
pause
endlocal
