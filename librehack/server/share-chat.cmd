@echo off
setlocal
cd /d "%~dp0"

curl.exe --silent --show-error --fail http://127.0.0.1:8000/v1/models -o NUL >nul 2>&1
if not errorlevel 1 goto model_ready

docker ps --filter "name=^/qwen3-vllm$" --filter "status=running" -q | findstr . >nul
if not errorlevel 1 goto model_ready

docker inspect qwen3-vllm >nul 2>&1
if not errorlevel 1 (
    docker start qwen3-vllm >nul
    if errorlevel 1 (
        echo Could not start the existing qwen3-vllm container.
        pause
        exit /b 1
    )
) else (
    docker compose up -d
    if errorlevel 1 (
        echo Could not start Docker Compose. Make sure Docker Desktop and NVIDIA Container Toolkit are ready.
        pause
        exit /b 1
    )
)

:model_ready
if not exist ".tools\cloudflared.exe" (
    echo Run install-cloudflared.cmd first.
    pause
    exit /b 1
)

py -3 remote_share.py
if errorlevel 1 pause
endlocal
