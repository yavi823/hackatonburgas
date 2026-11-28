#!/usr/bin/env python3
"""Run a temporary Cloudflare Quick Tunnel protected by an ephemeral share key."""

import os
import re
import secrets
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLOUDFLARED = HERE / ".tools" / "cloudflared.exe"
LOCAL_URL = "http://127.0.0.1:8765"
TUNNEL_URL = re.compile(r"https://[a-z0-9-]+\.trycloudflare\.com")
LINK_FILE = HERE / ".tools" / "private-share-link.txt"


def wait_local_server(local_server, timeout=600):
    deadline = time.monotonic() + timeout
    print("Starting local chat and waiting for vLLM", flush=True)
    while time.monotonic() < deadline:
        if local_server.poll() is not None:
            raise SystemExit("Local chat exited before becoming ready; port 8765 may already be in use.")
        try:
            with urllib.request.urlopen(LOCAL_URL, timeout=3) as response:
                if response.status == 200:
                    print("Local chat is ready.", flush=True)
                    return
        except (urllib.error.URLError, TimeoutError):
            time.sleep(2)
    raise SystemExit("Local chat did not start. Check Docker with: docker compose logs -f vllm")


def main():
    if not CLOUDFLARED.exists():
        raise SystemExit("Missing .tools\\cloudflared.exe. Run install-cloudflared.cmd first.")

    share_key = secrets.token_urlsafe(16)
    child_env = os.environ.copy()
    child_env["QWEN_SHARE_KEY"] = share_key
    local_server = subprocess.Popen(
        [sys.executable, "-u", str(HERE / "wifi_chat.py")],
        cwd=HERE,
        env=child_env,
        # Relay server output through this process so it remains visible even
        # when Windows starts the child without its own console window.
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        encoding="utf-8",
        errors="replace",
        bufsize=1,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )
    def relay_server_output():
        if local_server.stdout is not None:
            for line in local_server.stdout:
                print(line, end="", flush=True)

    server_output = threading.Thread(
        target=relay_server_output,
        name="qwen-server-log-relay",
        daemon=True,
    )
    server_output.start()
    tunnel = None
    try:
        wait_local_server(local_server)
        args = [str(CLOUDFLARED), "tunnel", "--url", LOCAL_URL]
        print("Starting private temporary share. Keep this window open.", flush=True)
        tunnel = subprocess.Popen(
            args,
            cwd=HERE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            encoding="utf-8",
            errors="replace",
            bufsize=1,
        )
        link_printed = False
        for line in tunnel.stdout:
            print(line, end="", flush=True)
            match = TUNNEL_URL.search(line)
            if match and match.group(0) != "https://api.trycloudflare.com" and not link_printed:
                private_link = f"{match.group(0)}#{share_key}"
                LINK_FILE.write_text(private_link + "\n", encoding="utf-8")
                print("\nPrivate chat link (share only with your friend):")
                print(f"{private_link}\n", flush=True)
                link_printed = True
        if tunnel.poll() not in (None, 0):
            raise SystemExit(f"cloudflared exited with code {tunnel.returncode}.")
    except KeyboardInterrupt:
        print("\nStopping the temporary share.", flush=True)
    finally:
        if tunnel and tunnel.poll() is None:
            tunnel.terminate()
            try:
                tunnel.wait(timeout=5)
            except subprocess.TimeoutExpired:
                tunnel.kill()
        if local_server.poll() is None:
            local_server.terminate()
            try:
                local_server.wait(timeout=5)
            except subprocess.TimeoutExpired:
                local_server.kill()
        if local_server.stdout is not None:
            local_server.stdout.close()
        server_output.join(timeout=2)


if __name__ == "__main__":
    main()
