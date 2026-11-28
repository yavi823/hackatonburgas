"""
host_bridge.py — Arduino → Prometheus bridge + SHA-256 audit log + LLM decisions.

Runs directly on the host machine (not in Docker) so it can access the COM port.

Ports used:
  :8001  — Prometheus metrics endpoint   (prometheus.yml scrapes this)
  :5000  — Alertmanager webhook + LLM    (alertmanager.yml posts here)

NOTE: Port 8000 is intentionally left free for the vLLM container
      (see librehack/server/compose.yaml).

Install dependencies:
  pip install pyserial prometheus-client flask requests

Usage:
  python host_bridge.py
"""

import hashlib
import json
import os
import threading
import time
import urllib.request
import urllib.error
from datetime import datetime, timezone

import serial
from flask import Flask, jsonify, request
from prometheus_client import Gauge, start_http_server

# ---------------------------------------------------------------------------
# SETTINGS — edit these before running
# ---------------------------------------------------------------------------
SERIAL_PORT = "COM5"       # Change to your Arduino port (check Arduino IDE)
BAUD_RATE = 115200
LOG_FILE = "audit_log.jsonl"

# Your existing vLLM server (started via librehack/server/compose.yaml)
LLM_API_BASE = "http://127.0.0.1:8000/v1"
LLM_MODEL = "Qwen3-8B-NVFP4"   # must match --served-model-name in compose.yaml

# Prometheus metrics port — MUST be 8001 (8000 is taken by vLLM)
METRICS_PORT = 8001

# wifi_chat.py server — Arduino sensor data is forwarded here so the existing
# EmergencyCoordinator in emergency_agent.py receives live readings.
WIFI_CHAT_URL = "http://127.0.0.1:8765"
# Must match emergency.guardian_key in librehack/server/network_config.json
GUARDIAN_KEY = "QwenFridgeDemo-2026!"
GUARDIAN_ID  = "arduino-nano-01"

# ---------------------------------------------------------------------------
# WHITELIST — only these 3 single-byte commands reach Arduino hardware
# ---------------------------------------------------------------------------
WHITELIST_COMMANDS = {
    "BACKUP_POWER": b"1",
    "BOOST_COOLING": b"2",
    "LOCKDOWN":      b"3",
}

# ---------------------------------------------------------------------------
# LLM system prompt (mirrors the safety policy in emergency_agent.py)
# ---------------------------------------------------------------------------
_LLM_SYSTEM = (
    "You are a refrigeration emergency classifier. "
    "Given an Alertmanager payload, respond with EXACTLY one word "
    "from this set: BACKUP_POWER, BOOST_COOLING, LOCKDOWN, NONE. "
    "No explanations. No other text. "
    "BACKUP_POWER → mains power lost. "
    "BOOST_COOLING / LOCKDOWN → temperature or sensor alert. "
    "NONE → insufficient evidence."
)

# ---------------------------------------------------------------------------
# Prometheus metrics
# ---------------------------------------------------------------------------
g_temp    = Gauge("fridge_temp_celsius",     "Current fridge temperature in Celsius")
g_max_temp= Gauge("fridge_max_temp_celsius", "Peak temperature stored in EEPROM")
g_power   = Gauge("fridge_power_ok",         "Mains 220V status (1=OK, 0=POWER_LOSS)")
g_lock    = Gauge("fridge_lockdown",         "Hardware lockdown status (1=LOCKED, 0=SAFE)")
g_sensor  = Gauge("fridge_sensor_ok",        "DS18B20 sensor health (1=OK, 0=CUT/ERROR)")

serial_lock = threading.Lock()
ser_conn: serial.Serial | None = None
app = Flask(__name__)

# Monotonically increasing sequence number for guardian reports
_seq_lock = threading.Lock()
_seq = 0
_boot_id = str(int(time.time()))   # stable per process run


def _next_seq() -> int:
    global _seq
    with _seq_lock:
        _seq += 1
        return _seq


# ---------------------------------------------------------------------------
# Forward Arduino sensor readings to wifi_chat.py's EmergencyCoordinator
# ---------------------------------------------------------------------------
def _post_guardian_to_server(temp_c: float) -> None:
    """
    Send a guardian report to wifi_chat.py /api/emergency/guardian.
    This feeds the existing EmergencyCoordinator (emergency_agent.py)
    with real hardware data from the Arduino so it can trigger LLM plans.
    """
    payload = {
        "temperature_c": temp_c,
        "sensors_c": [temp_c],
        "guardian_id": GUARDIAN_ID,
        "boot_id": _boot_id,
        "seq": _next_seq(),
    }
    try:
        req = urllib.request.Request(
            WIFI_CHAT_URL.rstrip("/") + "/api/emergency/guardian",
            data=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
            headers={
                "Content-Type": "application/json",
                "Authorization": f"Bearer {GUARDIAN_KEY}",
            },
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=5):
            pass
    except Exception as exc:
        # Non-fatal — wifi_chat.py might not be running yet
        print(f"[INFO] Guardian forward skipped: {exc}")


# ---------------------------------------------------------------------------
# SHA-256 tamper-evident log
# ---------------------------------------------------------------------------
def _get_last_hash() -> str:
    if not os.path.exists(LOG_FILE):
        return "GENESIS"
    with open(LOG_FILE, "r", encoding="utf-8") as f:
        lines = [ln.strip() for ln in f if ln.strip()]
    return json.loads(lines[-1])["hash"] if lines else "GENESIS"


def append_secure_log(event_type: str, payload: dict) -> None:
    prev_hash = _get_last_hash()
    entry = {
        "timestamp": datetime.now(timezone.utc).isoformat(),
        "event":     event_type,
        "data":      payload,
        "prev_hash": prev_hash,
    }
    raw = json.dumps(entry, sort_keys=True, ensure_ascii=False).encode("utf-8")
    entry["hash"] = hashlib.sha256(raw).hexdigest()
    with open(LOG_FILE, "a", encoding="utf-8") as f:
        f.write(json.dumps(entry, ensure_ascii=False) + "\n")


# ---------------------------------------------------------------------------
# Send a whitelisted single-byte command to Arduino
# ---------------------------------------------------------------------------
def send_safe_command(cmd_name: str) -> bool:
    cmd_byte = WHITELIST_COMMANDS.get(cmd_name)
    if not cmd_byte:
        append_secure_log("BLOCKED_COMMAND", {"attempted": cmd_name})
        return False
    with serial_lock:
        if ser_conn and ser_conn.is_open:
            ser_conn.write(cmd_byte)
            append_secure_log("EXECUTED_WHITELIST_CMD", {"command": cmd_name})
            return True
    return False


# ---------------------------------------------------------------------------
# Ask the local Qwen3 LLM (vLLM OpenAI-compatible endpoint)
# ---------------------------------------------------------------------------
def ask_local_llm(alert_payload: dict) -> str:
    """
    Calls the existing vLLM server (librehack/server/compose.yaml).
    Returns one of: BACKUP_POWER, BOOST_COOLING, LOCKDOWN, NONE.
    Falls back to rule-based logic if the model is unavailable.
    """
    user_message = json.dumps(alert_payload, ensure_ascii=False)[:2000]
    payload = {
        "model": LLM_MODEL,
        "messages": [
            {"role": "system", "content": _LLM_SYSTEM},
            {"role": "user",   "content": user_message},
        ],
        "temperature": 0.0,
        "max_tokens": 8,
        "chat_template_kwargs": {"enable_thinking": False},
    }
    try:
        req = urllib.request.Request(
            LLM_API_BASE.rstrip("/") + "/chat/completions",
            data=json.dumps(payload, ensure_ascii=False).encode("utf-8"),
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=30) as resp:
            result = json.loads(resp.read())
        raw = result["choices"][0]["message"].get("content", "").strip().upper()
        # Accept only whitelisted tokens; strip punctuation just in case
        for token in ("BACKUP_POWER", "BOOST_COOLING", "LOCKDOWN", "NONE"):
            if token in raw:
                return token
        return "NONE"
    except (urllib.error.URLError, TimeoutError, KeyError, IndexError, ValueError) as exc:
        print(f"[WARN] LLM unavailable ({exc}), falling back to rule-based logic")
        # Rule-based fallback identical to the emergency_agent.py strategy
        alerts = alert_payload.get("alerts", [])
        for a in alerts:
            name = a.get("labels", {}).get("alertname", "")
            if name == "PowerLoss":
                return "BACKUP_POWER"
            if name in ("HighTemp", "SensorOrLinkLost"):
                return "LOCKDOWN"
        return "NONE"


# ---------------------------------------------------------------------------
# Alertmanager webhook (port 5000)  — kept for direct fallback
# ---------------------------------------------------------------------------
@app.route("/alert", methods=["POST"])
def handle_alertmanager_webhook():
    data = request.get_json(force=True, silent=True) or {}
    append_secure_log("ALERTMANAGER_WEBHOOK", data)

    decision = ask_local_llm(data)
    executed = False
    if decision != "NONE":
        executed = send_safe_command(decision)

    append_secure_log("LLM_DECISION", {"decision": decision, "executed": executed})
    return jsonify({"llm_decision": decision, "executed": executed}), 200


# ---------------------------------------------------------------------------
# /cmd endpoint — called by wifi_chat.py after its LLM makes a decision.
# This is the bridge between the software stack and the Arduino serial port.
# ---------------------------------------------------------------------------
@app.route("/cmd", methods=["POST"])
def handle_cmd():
    data = request.get_json(force=True, silent=True) or {}
    cmd = data.get("command", "").strip().upper()
    executed = send_safe_command(cmd)
    return jsonify({"command": cmd, "executed": executed}), 200


# ---------------------------------------------------------------------------
# Arduino serial reader (background thread)
# ---------------------------------------------------------------------------
def serial_reader_loop() -> None:
    global ser_conn
    last_lock = None
    last_power = None

    while True:
        try:
            with serial_lock:
                ser_conn = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=2)
            print(f"[OK] Connected to Arduino on {SERIAL_PORT}")
            time.sleep(2)  # Arduino Nano resets on port open; wait for it

            while True:
                line = ser_conn.readline().decode("utf-8", errors="ignore").strip()
                if not line:
                    continue

                if line.startswith("EVENT:"):
                    append_secure_log("ARDUINO_EVENT", {"raw": line})
                    print("[EVENT]", line)
                    continue

                if line.startswith("TEMP:"):
                    try:
                        parts = dict(item.split(":") for item in line.split(","))
                        temp  = float(parts["TEMP"])
                        pwr   = int(parts["PWR"])
                        lock  = int(parts["LOCK"])
                        maxt  = float(parts["MAXT"])
                        sens  = int(parts["SENS"])
                    except (KeyError, ValueError):
                        continue

                    g_temp.set(temp)
                    g_power.set(pwr)
                    g_lock.set(lock)
                    g_max_temp.set(maxt)
                    g_sensor.set(sens)

                    # Forward valid temperature to wifi_chat.py's EmergencyCoordinator
                    if sens and temp > -100:
                        _post_guardian_to_server(temp)

                    # Only log on critical state changes to spare disk
                    if lock != last_lock or pwr != last_power:
                        append_secure_log("STATE_CHANGE", parts)
                        last_lock = lock
                        last_power = pwr

        except Exception as exc:
            print(f"[WARN] Arduino connection problem: {exc}")
            g_sensor.set(0)   # signals Prometheus that the link is down
            time.sleep(3)


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------
if __name__ == "__main__":
    start_http_server(METRICS_PORT)
    print(f"[OK] Prometheus metrics → http://localhost:{METRICS_PORT}/metrics")
    print(f"[OK] LLM endpoint       → {LLM_API_BASE}  (model: {LLM_MODEL})")

    t = threading.Thread(target=serial_reader_loop, daemon=True)
    t.start()

    print("[OK] Alertmanager webhook → http://localhost:5000/alert")
    app.run(host="0.0.0.0", port=5000)
