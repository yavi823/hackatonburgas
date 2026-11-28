"""Download the official Prometheus Windows x64 release into the ignored .tools directory."""

import json
import sys
import urllib.request
import zipfile
from pathlib import Path


HERE = Path(__file__).resolve().parent
TOOLS = HERE / ".tools"
API = "https://api.github.com/repos/prometheus/prometheus/releases/latest"


def main():
    TOOLS.mkdir(parents=True, exist_ok=True)
    request = urllib.request.Request(API, headers={"Accept": "application/vnd.github+json", "User-Agent": "fridge-agent-setup"})
    with urllib.request.urlopen(request, timeout=30) as response:
        release = json.loads(response.read())
    asset = next((item for item in release.get("assets", [])
                  if item.get("name", "").endswith(".windows-amd64.zip")
                  and item.get("name", "").startswith("prometheus-")), None)
    if asset is None:
        raise SystemExit("Latest official Prometheus release has no Windows x64 ZIP asset.")
    archive_path = TOOLS / asset["name"]
    print(f"Downloading Prometheus {release.get('tag_name', '')}...")
    request = urllib.request.Request(asset["browser_download_url"], headers={"User-Agent": "fridge-agent-setup"})
    with urllib.request.urlopen(request, timeout=120) as response, archive_path.open("wb") as target:
        while True:
            chunk = response.read(1024 * 1024)
            if not chunk:
                break
            target.write(chunk)
    with zipfile.ZipFile(archive_path) as archive:
        exe_name = next((name for name in archive.namelist() if name.endswith("/prometheus.exe")), None)
        if not exe_name:
            raise SystemExit("The Prometheus ZIP did not contain prometheus.exe")
        with archive.open(exe_name) as source, (TOOLS / "prometheus.exe").open("wb") as target:
            while True:
                chunk = source.read(1024 * 1024)
                if not chunk:
                    break
                target.write(chunk)
    archive_path.unlink(missing_ok=True)
    print(f"Installed {TOOLS / 'prometheus.exe'}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, zipfile.BadZipFile) as error:
        print(f"Prometheus installation failed: {error}", file=sys.stderr)
        raise SystemExit(1)
