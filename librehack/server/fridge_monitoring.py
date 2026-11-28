"""Episode event journal and compact SVG temperature graphs."""

import json
import math
import os
import time
import urllib.parse
import urllib.request
from datetime import datetime, timezone
from pathlib import Path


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
        record = {"time": datetime.now(timezone.utc).isoformat(timespec="milliseconds"),
                  "episode_id": episode_id, "event": event, **fields}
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
        path = self.graph_dir / f"{episode_id}-segment-{segment}.svg"
        path.parent.mkdir(parents=True, exist_ok=True)
        svg = self._svg(episode_id, series, source, threshold_c)
        path.write_text(svg, encoding="utf-8")
        return path, source, self._sparkline(series.get("guardian_max", []))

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

    @staticmethod
    def _svg(episode_id, series, source, threshold_c):
        width, height = 900, 430
        left, right, top, bottom = 76, 30, 70, 72
        plot_w, plot_h = width - left - right, height - top - bottom
        points = [point for values in series.values() for point in values]
        if not points:
            points = [(time.time(), 0.0)]
        x_min, x_max = min(stamp for stamp, _ in points), max(stamp for stamp, _ in points)
        y_min, y_max = min(value for _, value in points), max(value for _, value in points)
        pad = max(1.0, (y_max - y_min) * 0.12)
        y_min, y_max = min(y_min - pad, threshold_c - 0.5), max(y_max + pad, threshold_c + 0.5)
        if x_min == x_max:
            x_max = x_min + 1
        def x(stamp): return left + (stamp - x_min) / (x_max - x_min) * plot_w
        def y(value): return top + (y_max - value) / (y_max - y_min) * plot_h
        colors = {"guardian_max": "#ef5350", "fridge_sim": "#42a5f5"}
        labels = {"guardian_max": "Guardian max", "fridge_sim": "Fridge simulator"}
        parts = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" viewBox="0 0 {width} {height}">',
                 '<rect width="100%" height="100%" fill="#10131b"/>',
                 f'<text x="{left}" y="30" fill="#f3f5fa" font-family="Segoe UI,Arial" font-size="20">Fridge recovery · {episode_id}</text>',
                 f'<text x="{left}" y="51" fill="#aab2c5" font-family="Segoe UI,Arial" font-size="12">{source} · UTC epoch {int(x_min)}–{int(x_max)}</text>']
        for index in range(5):
            value = y_min + (y_max - y_min) * index / 4
            yy = y(value)
            parts.append(f'<line x1="{left}" y1="{yy:.1f}" x2="{width-right}" y2="{yy:.1f}" stroke="#30394d"/>')
            parts.append(f'<text x="{left-10}" y="{yy+4:.1f}" fill="#aab2c5" text-anchor="end" font-family="Segoe UI,Arial" font-size="12">{value:.1f}°C</text>')
        parts.append(f'<line x1="{left}" y1="{top}" x2="{left}" y2="{height-bottom}" stroke="#8791a5"/>')
        parts.append(f'<line x1="{left}" y1="{height-bottom}" x2="{width-right}" y2="{height-bottom}" stroke="#8791a5"/>')
        for index in range(3):
            stamp = x_min + (x_max - x_min) * index / 2
            label = datetime.fromtimestamp(stamp, timezone.utc).strftime("%H:%M:%S UTC")
            parts.append(f'<text x="{x(stamp):.1f}" y="{height-bottom+22}" fill="#aab2c5" text-anchor="middle" font-family="Segoe UI,Arial" font-size="11">{label}</text>')
        threshold_y = y(threshold_c)
        parts.append(f'<line x1="{left}" y1="{threshold_y:.1f}" x2="{width-right}" y2="{threshold_y:.1f}" stroke="#ffca28" stroke-dasharray="7 5"/>')
        parts.append(f'<text x="{width-right-4}" y="{threshold_y-5:.1f}" text-anchor="end" fill="#ffca28" font-family="Segoe UI,Arial" font-size="12">guardian threshold {threshold_c:g}°C</text>')
        for key in ("guardian_max", "fridge_sim"):
            values = sorted(series.get(key, []))
            if values:
                coords = " ".join(f"{x(stamp):.1f},{y(value):.1f}" for stamp, value in values)
                parts.append(f'<polyline fill="none" stroke="{colors[key]}" stroke-width="3" points="{coords}"/>')
                for stamp, value in values:
                    parts.append(f'<circle cx="{x(stamp):.1f}" cy="{y(value):.1f}" r="3" fill="{colors[key]}"/>')
        legend_y = height - 28
        for index, key in enumerate(("guardian_max", "fridge_sim")):
            lx = left + index * 210
            parts.append(f'<line x1="{lx}" y1="{legend_y-4}" x2="{lx+24}" y2="{legend_y-4}" stroke="{colors[key]}" stroke-width="3"/>')
            parts.append(f'<text x="{lx+31}" y="{legend_y}" fill="#edf0f7" font-family="Segoe UI,Arial" font-size="13">{labels[key]}</text>')
        parts.append('</svg>')
        return "\n".join(parts)
