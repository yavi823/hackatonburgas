"""Episode event journal, Matplotlib graphs, and email reports."""

import json
import math
import os
import smtplib
import ssl
import time
import urllib.parse
import urllib.request
from datetime import datetime, timezone
from email.message import EmailMessage
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.dates as mdates
from matplotlib.backends.backend_agg import FigureCanvasAgg
from matplotlib.figure import Figure


class FridgeEpisodeMonitor:
    def __init__(self, base_dir, prometheus_url=None):
        self.base_dir = Path(base_dir)
        self.log_dir = self.base_dir / ".tools" / "episode_logs"
        self.graph_dir = self.base_dir / ".tools" / "episode_graphs"
        self.prometheus_url = (prometheus_url or os.environ.get("QWEN_PROMETHEUS_URL", "http://127.0.0.1:9090")).rstrip("/")

    def record(self, episode_id, event, **fields):
        if not episode_id:
            return
        self.log_dir.mkdir(parents=True, exist_ok=True)
        sample_epoch = fields.pop("time", None)
        record = {"episode_id": episode_id, "event": event, **fields,
                  "time": datetime.now(timezone.utc).isoformat(timespec="milliseconds")}
        if sample_epoch is not None:
            record["sample_time_epoch"] = sample_epoch
        path = self.log_dir / f"{episode_id}.jsonl"
        with path.open("a", encoding="utf-8") as stream:
            stream.write(json.dumps(record, ensure_ascii=True, separators=(",", ":"), default=str) + "\n")

    def render_graph(self, episode_id, start_time, end_time, fallback_samples, segment=1, threshold_c=30.0):
        """Render two Prometheus time series, falling back to accepted telemetry if unavailable."""
        series = self._query_prometheus(start_time, end_time)
        source = "Prometheus scrape"
        if not series.get("guardian_max") and not series.get("fridge_sim"):
            source = "accepted ESP32 telemetry (Prometheus unavailable or not scraped yet)"
            series = {
                "guardian_max": [(p["time"], p["guardian_max"]) for p in fallback_samples],
                "fridge_sim": [(p["time"], p["fridge_sim"]) for p in fallback_samples],
            }
        stem = f"{episode_id}-segment-{segment}"
        png_path, svg_path = self._write_graph(stem, episode_id, series, source, threshold_c)
        return png_path, svg_path, source, self._sparkline(series.get("guardian_max", []))

    def render_episode_graph(self, episode_id, start_time, end_time, fallback_samples, threshold_c=30.0):
        """Render a single chart covering every alert/recovery cycle in an episode."""
        series = self._query_prometheus(start_time, end_time)
        source = "Prometheus scrape"
        if not series.get("guardian_max") and not series.get("fridge_sim"):
            source = "accepted ESP32 telemetry (Prometheus unavailable or not scraped yet)"
            series = {
                "guardian_max": [(p["time"], p["guardian_max"]) for p in fallback_samples],
                "fridge_sim": [(p["time"], p["fridge_sim"]) for p in fallback_samples],
            }
        png_path, svg_path = self._write_graph(f"{episode_id}-episode", episode_id, series, source, threshold_c)
        return png_path, svg_path, source, self._sparkline(series.get("guardian_max", []))

    def _write_graph(self, stem, episode_id, series, source, threshold_c):
        png_path = self.graph_dir / f"{stem}.png"
        svg_path = self.graph_dir / f"{stem}.svg"
        self.graph_dir.mkdir(parents=True, exist_ok=True)
        points = [item for values in series.values() for item in values]
        if not points:
            points = [(time.time(), threshold_c)]
        start_dt = datetime.fromtimestamp(min(t for t, _ in points), timezone.utc)
        end_dt = datetime.fromtimestamp(max(t for t, _ in points), timezone.utc)
        fig = Figure(figsize=(12, 6.5), dpi=160, facecolor="#101722", constrained_layout=True)
        FigureCanvasAgg(fig)
        ax = fig.subplots()
        ax.set_facecolor("#172231")
        colors = {"guardian_max": "#ff6b6b", "fridge_sim": "#55b9ff"}
        labels = {"guardian_max": "Guardian sensor · authoritative", "fridge_sim": "Fridge simulator"}
        for key in ("guardian_max", "fridge_sim"):
            values = sorted(series.get(key, []))
            if values:
                stamps = [datetime.fromtimestamp(stamp, timezone.utc) for stamp, _ in values]
                temps = [value for _, value in values]
                ax.plot(stamps, temps, color=colors[key], label=labels[key], linewidth=2.4,
                        marker="o", markersize=3.2, alpha=0.95)
        ax.axhline(threshold_c, color="#ffd166", linewidth=1.6, linestyle=(0, (5, 4)),
                   label=f"Guardian threshold · {threshold_c:g} °C")
        ax.fill_between([start_dt, end_dt], threshold_c, threshold_c + 0.001,
                        color="#ffd166", alpha=0.08)
        ax.set_title(f"Fridge emergency episode {episode_id}", color="#f3f6fc", fontsize=15, loc="left", pad=16)
        ax.set_ylabel("Temperature (°C)", color="#d8e0ed")
        ax.set_xlabel("Time (UTC)", color="#d8e0ed")
        ax.xaxis.set_major_formatter(mdates.DateFormatter("%H:%M:%S", tz=timezone.utc))
        fig.autofmt_xdate(rotation=0, ha="center")
        ax.grid(True, color="#778399", alpha=0.22, linewidth=0.8)
        ax.tick_params(colors="#b8c4d6")
        for spine in ax.spines.values():
            spine.set_color("#46556b")
        ax.legend(loc="best", facecolor="#1d2a3b", edgecolor="#46556b", labelcolor="#f3f6fc", framealpha=0.96)
        fig.text(0.01, 0.005, f"{source}  ·  {start_dt.isoformat(timespec='seconds')} — {end_dt.isoformat(timespec='seconds')}",
                 color="#9eabc0", fontsize=8)
        fig.savefig(png_path, dpi=160, facecolor=fig.get_facecolor())
        fig.savefig(svg_path, facecolor=fig.get_facecolor())
        fig.clear()
        return png_path, svg_path

    @staticmethod
    def send_episode_email(config, episode_id, outcome, started_at, ended_at, png_path, svg_path):
        if not config.get("enabled"):
            return False, "email report disabled"
        recipient = str(config.get("to_email", "")).strip()
        sender = str(config.get("from_email", "")).strip()
        smtp_user = str(config.get("smtp_username", "")).strip()
        smtp_password = str(config.get("smtp_password", ""))
        host = str(config.get("smtp_host", "")).strip()
        port = int(config.get("smtp_port", 587))
        if not all((recipient, sender, smtp_user, smtp_password, host)):
            return False, "email report settings are incomplete"

        message = EmailMessage()
        message["Subject"] = f"Fridge alert episode {episode_id}: {outcome}"
        message["From"] = sender
        message["To"] = recipient
        start_label = datetime.fromtimestamp(started_at, timezone.utc).isoformat(timespec="seconds")
        end_label = datetime.fromtimestamp(ended_at, timezone.utc).isoformat(timespec="seconds")
        message.set_content(
            f"Fridge emergency episode {episode_id} ended with status: {outcome}.\n"
            f"Started: {start_label}\nEnded: {end_label}\n\n"
            "The temperature graph is embedded in the HTML version and attached as PNG and SVG."
        )
        message.add_alternative(
            f"<html><body><h2>Fridge emergency episode {episode_id}</h2>"
            f"<p>Status: <b>{outcome}</b><br>Started: {start_label}<br>Ended: {end_label}</p>"
            "<p>Temperature readings across the alert episode:</p>"
            "<img src=\"cid:episode-graph\" alt=\"Fridge episode temperature graph\" "
            "style=\"max-width:100%;height:auto\"></body></html>",
            subtype="html",
        )
        html = message.get_payload()[-1]
        html.add_related(Path(png_path).read_bytes(), maintype="image", subtype="png", cid="<episode-graph>",
                         filename=Path(png_path).name)
        message.add_attachment(Path(png_path).read_bytes(), maintype="image", subtype="png",
                               filename=Path(png_path).name)
        message.add_attachment(Path(svg_path).read_bytes(), maintype="image", subtype="svg+xml",
                               filename=Path(svg_path).name)
        context = ssl.create_default_context()
        if port == 465:
            with smtplib.SMTP_SSL(host, port, timeout=20, context=context) as server:
                server.login(smtp_user, smtp_password)
                server.send_message(message)
        else:
            with smtplib.SMTP(host, port, timeout=20) as server:
                server.ehlo()
                server.starttls(context=context)
                server.ehlo()
                server.login(smtp_user, smtp_password)
                server.send_message(message)
        return True, recipient

    def _query_prometheus(self, start_time, end_time):
        result = {"guardian_max": [], "fridge_sim": []}
        start = max(0.0, start_time)
        end = end_time + 5
        for metric, key in (("fridge_temperature_c{source=\"guardian_max\"}", "guardian_max"),
                            ("fridge_temperature_c{source=\"fridge_sim\"}", "fridge_sim")):
            query = urllib.parse.urlencode({"query": metric, "start": start, "end": end, "step": "5s"})
            try:
                with urllib.request.urlopen(f"{self.prometheus_url}/api/v1/query_range?{query}", timeout=1.5) as response:
                    payload = json.loads(response.read(1_000_000))
                if payload.get("status") != "success":
                    continue
                for item in payload.get("data", {}).get("result", []):
                    result[key].extend((float(stamp), float(value)) for stamp, value in item.get("values", [])
                                       if math.isfinite(float(value)))
            except (OSError, ValueError, KeyError, TypeError, json.JSONDecodeError):
                continue
        return result

    @staticmethod
    def _sparkline(points):
        values = [value for _, value in points if math.isfinite(value)]
        if not values:
            return "(no samples)"
        # ASCII-only so the Windows CMD/CP1252 terminal can print the graph log.
        glyphs = ".:-=+*#"
        low, high = min(values), max(values)
        if high == low:
            return glyphs[3] * len(values)
        return "".join(glyphs[round((v - low) / (high - low) * (len(glyphs) - 1))] for v in values)
