#!/usr/bin/env python3
"""Run a temporary Cloudflare Quick Tunnel protected by an ephemeral share key."""

import os
import importlib.util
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
PROMETHEUS = HERE / ".tools" / "prometheus.exe"
PROMETHEUS_CONFIG = HERE / "prometheus.yml"
METRICS_TOKEN_FILE = HERE / ".tools" / "prometheus_scrape_token"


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
        except (urllib.error.URLError, TimeoutError, OSError):
            # A stale listener may accept then immediately close the probe.
            # Keep checking our child so its startup/bind error is reported
            # instead of leaking http.client.RemoteDisconnected to the user.
            if local_server.poll() is not None:
                raise SystemExit(
                    "Local chat exited before becoming ready. Port 8765 may be held by an older server; "
                    "check it with: netstat -ano | findstr :8765"
                )
            time.sleep(2)
    raise SystemExit("Local chat did not start. Check Docker with: docker compose logs -f vllm")


def ensure_monitoring_dependencies():
    """Install the exporter and graph libraries into this launcher interpreter if missing."""
    missing = []
    if importlib.util.find_spec("prometheus_client") is None:
        missing.append("prometheus-client>=0.21,<1")
    if importlib.util.find_spec("matplotlib") is None:
        missing.append("matplotlib>=3.9,<4")
    if not missing:
        return
    print(f"Installing monitoring dependencies for {sys.executable}...", flush=True)
    try:
        subprocess.run(
            [sys.executable, "-m", "pip", "install", *missing],
            cwd=HERE, check=True,
        )
    except (OSError, subprocess.CalledProcessError) as error:
        raise SystemExit(
            "Could not install the monitoring dependencies into the Python used by share-chat. "
            f"Run: \"{sys.executable}\" -m pip install " + " ".join(missing)
        ) from error


def main():
    if not CLOUDFLARED.exists():
        raise SystemExit("Missing .tools\\cloudflared.exe. Run install-cloudflared.cmd first.")

    ensure_monitoring_dependencies()
    share_key = secrets.token_urlsafe(16)
    metrics_key = secrets.token_urlsafe(32)
    HERE.joinpath(".tools").mkdir(parents=True, exist_ok=True)
    METRICS_TOKEN_FILE.write_text(metrics_key, encoding="ascii")
    child_env = os.environ.copy()
    child_env["QWEN_SHARE_KEY"] = share_key
    child_env["QWEN_METRICS_TOKEN"] = metrics_key
    child_env["QWEN_PROMETHEUS_URL"] = "http://127.0.0.1:9090"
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
    prometheus = None
    prometheus_output = None
    prometheus_reader = None
    tunnel = None
    try:
        wait_local_server(local_server)
        if not PROMETHEUS.exists():
            try:
                subprocess.run([sys.executable, str(HERE / "install_prometheus.py")], cwd=HERE, check=True)
            except (OSError, subprocess.CalledProcessError) as error:
                print(f"Prometheus setup failed ({error}); episode graphs will use accepted telemetry samples.", flush=True)
        if PROMETHEUS.exists():
            prometheus = subprocess.Popen(
                [str(PROMETHEUS), f"--config.file={PROMETHEUS_CONFIG}",
                 "--storage.tsdb.path=.tools/prometheus-data", "--storage.tsdb.retention.time=7d",
                 "--web.listen-address=127.0.0.1:9090"],
                cwd=HERE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, encoding="utf-8", errors="replace", bufsize=1,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
            )
            def relay_prometheus_output():
                if prometheus.stdout is not None:
                    for line in prometheus.stdout:
                        print(f"[prometheus] {line}", end="", flush=True)
            prometheus_reader = threading.Thread(target=relay_prometheus_output, name="prometheus-log-relay", daemon=True)
            prometheus_reader.start()
            print("Prometheus metrics UI: http://127.0.0.1:9090/graph (localhost only).", flush=True)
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
        if prometheus and prometheus.poll() is None:
            prometheus.terminate()
            try:
                prometheus.wait(timeout=5)
            except subprocess.TimeoutExpired:
                prometheus.kill()
        if local_server.poll() is None:
            local_server.terminate()
            try:
                local_server.wait(timeout=5)
            except subprocess.TimeoutExpired:
                local_server.kill()
        if local_server.stdout is not None:
            local_server.stdout.close()
        server_output.join(timeout=2)
        if prometheus and prometheus.stdout is not None:
            prometheus.stdout.close()
        if prometheus_reader:
            prometheus_reader.join(timeout=2)


if __name__ == "__main__":
    main()
