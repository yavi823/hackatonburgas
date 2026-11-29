# Hackathon Burgas
# Hackathon Burgas — AI-Driven Refrigeration Guardian

See [the LibreHack Qwen ESP32 setup](librehack/setup.md) for Arduino IDE examples and the matching Qwen server.
An IoT + LLM emergency-response system built at Hackathon Burgas.  
An ESP32 watches real DS18B20 temperature sensors; when a threshold is breached it notifies a local Qwen3 LLM via a Cloudflare HTTPS tunnel, the LLM reasons about the situation and dispatches typed commands back to the ESP32 — all without any cloud model or external API key.

---

## Project overview

```
hackatonburgas/
├── App/offline-guardian/      # Standalone Arduino Nano guardian + Docker monitoring stack
├── LedController/             # Simulated fridge firmware (second ESP32, HTTP-poll variant)
├── TempTriggerQwen/           # Combined guardian + fridge simulator firmware (main sketch)
└── librehack/                 # QwenChatClient Arduino library + host server
    ├── src/                   # Reusable C/C++ Qwen client (fixed-buffer, HTTPS)
    ├── examples/              # QwenSampleRequest, QwenSerialChat
    └── server/                # Python host: vLLM bridge, emergency agent, Prometheus
```

---

## Architecture

```
DS18B20 sensors ──► ESP32 (TempTriggerQwen)
                         │  reads temps every 1 s
                         │  threshold crossed → alert_mode=true
                         │  sends combined telemetry every 10 s over WSS
                         ▼
         Cloudflare Tunnel (HTTPS/WSS) — outbound only, no port-forward
                         │
                         ▼
         Python host server (wifi_chat.py)
           ├── EmergencyCoordinator (emergency_agent.py)
           │     ├── authenticates guardian bearer key
           │     ├── de-duplicates by sequence number (SQLite)
           │     ├── retrieves matching playbooks & commands from Chroma vector DB
           │     ├── sends structured snapshot to vLLM (Qwen3-8B)
           │     └── validates JSON output → queues typed task
           ├── Policy/dispatch layer
           │     checks: schema, command_id, arg ranges, guardian freshness, expiry
           └── pushes task over open WSS connection to ESP32
                         │
                         ▼
         ESP32 receives task → validates allowlist & expiry → executes local function
         ESP32 acknowledges → server records result
```

There is also an **offline fallback path** (`App/offline-guardian/`) where an Arduino Nano runs a fully autonomous guardian that works without any network connection.

---

## Components

### 1. `TempTriggerQwen` — Main ESP32 firmware

**What it does:**
- Reads two DS18B20 sensors on a 1-Wire bus (GPIO 33).
- If either sensor ≥ 30 °C, opens an **emergency episode** and sends telemetry immediately.
- Sends a combined JSON snapshot over an authenticated WebSocket connection every **10 seconds**.
- Receives pushed task messages from the server and executes them from a compiled command switch.
- Simulates a fridge (temperature physics, cooling/defrost/fan/door/shutdown modes) on the same board.
- Outputs GPIO signals: GPIO 27 = HIGH when simulated fridge ≥ 30 °C; GPIO 26 = HIGH while fan is active.
- Synchronises wall-clock time with NTP (`pool.ntp.org`, `time.cloudflare.com`); timestamps shown in Bulgarian local time.

**Key configuration (`TempTriggerQwen/config.h`):**

| Constant | Default | Description |
|---|---|---|
| `WIFI_SSID` / `WIFI_PASSWORD` | — | 2.4 GHz network |
| `TUNNEL_HOST` | trycloudflare.com hostname | Update when tunnel restarts |
| `GUARDIAN_API_KEY` | `QwenFridgeDemo-2026!` | Replace for non-demo use |
| `TEMP_THRESHOLD_C` | 30 °C | Emergency trigger |
| `FRIDGE_BOOT_TEMP_C` | 25 °C | Simulator start temperature |
| `EPISODE_COOLDOWN_MS` | 120 000 ms | Memory window after recovery |
| `FRIDGE_REPORT_INTERVAL_MS` | 10 000 ms | Normal telemetry cadence |

**Arduino libraries required:**  
`ArduinoJson 6.21.x`, `OneWire`, `DallasTemperature`

---

### 2. `LedController` — Standalone fridge simulator (HTTP-poll variant)

An alternative ESP32 sketch where the fridge simulator is a **separate device** from the guardian.  
Uses HTTP polling (`POST /api/emergency/next`) instead of WebSocket push.  
LED indicators on GPIO 12 (green), 14 (yellow), 27 (red), 26 (fan).

---

### 3. `librehack` — QwenChatClient Arduino library + host server

#### Library (`librehack/src/`)

A reusable fixed-buffer C/C++ Qwen client for ESP32:

```cpp
qwen_client_t client;
char chat_id[QWEN_CHAT_ID_CAP];
char answer[3072];

qwen_esp32_setup(&client, TUNNEL_HOST, SHARE_TOKEN);
qwen_client_set_max_tokens(&client, 96);
qwen_chat_create(&client, chat_id, sizeof(chat_id));
qwen_chat_send(&client, chat_id, "Your prompt", answer, sizeof(answer));
```

- TLS certificate validation stays **enabled** via Arduino-ESP32's built-in CA bundle.
- Fixed static buffers — no heap allocation after init.

#### Examples

| Sketch | Description |
|---|---|
| `QwenSampleRequest` | Sends one prompt at boot, prints reply to Serial Monitor |
| `QwenSerialChat` | Interactive chat in Serial Monitor; `/new`, `/reset`, `/help` commands |

#### Host server (`librehack/server/`)

Python server started by `share-chat.cmd`.

| File | Role |
|---|---|
| `wifi_chat.py` | HTTP/WebSocket server; chat UI; emergency API endpoints |
| `emergency_agent.py` | `EmergencyCoordinator`: episode lifecycle, LLM planning, task dispatch |
| `fridge_metrics.py` | Prometheus metric registration and update |
| `command_store.py` | Loads `commands.json`; Chroma vector index for command retrieval |
| `remote_share.py` | Downloads Cloudflare `cloudflared`, starts tunnel, starts Prometheus |
| `compose.yaml` | Docker Compose: `vllm/vllm-openai` serving `Qwen3-8B-NVFP4` on port 8000 |
| `commands.example.json` | Catalogue of 9 simulator commands with parameter schemas |
| `playbooks.example.json` | Curated symptom/action playbook pairs indexed in Chroma |
| `network_config.example.json` | Server config template (copy to `network_config.json`) |
| `requirements-emergency.txt` | Extra Python deps for the emergency/vector path |

---

### 4. `App/offline-guardian` — Standalone offline monitoring stack

An **Arduino Nano**-based guardian that works without any cloud dependency.

| File | Role |
|---|---|
| `arduino_guardian.ino` | Nano firmware: DS18B20, 220 V detector, relay, buzzer, EEPROM lockdown, serial telemetry |
| `host_bridge.py` | Reads Nano serial port → Prometheus metrics → Alertmanager webhook → local Qwen3 LLM decision → whitelisted serial command to Nano |
| `docker-compose.yml` | Prometheus (port 9091), Alertmanager (port 9094), Grafana (port 3001) |
| `prometheus.yml` / `alerts.yml` | Scrape config and alert rules |
| `alertmanager.yml` | Routes alerts to `host_bridge.py`'s webhook |
| `verify_log.py` | Verifies the SHA-256 tamper-evident audit log |

**Arduino Nano whitelist commands** (only these three bytes ever reach hardware):

| Byte | Command | Action |
|---|---|---|
| `'1'` | `BACKUP_POWER` | Activate relay |
| `'2'` | `BOOST_COOLING` | Log event |
| `'3'` | `LOCKDOWN` | Latch relay + EEPROM |

The Nano's local guard fires autonomously (no PC needed): if temperature > 28 °C, sensor fails, or mains 220 V is lost, it latches `LOCKDOWN` and saves state to EEPROM.

---

## Episode lifecycle

```
IDLE ──(guardian ≥ 30 °C)──► ACTIVE
ACTIVE ──(guardian < 30 °C)──► COOLDOWN  (episode memory kept 120 s)
COOLDOWN ──(breach again before timeout)──► ACTIVE  (same episode)
COOLDOWN ──(120 s expires below 30 °C)──► CLOSED
```

Only authenticated guardian readings advance the lifecycle.  
Fridge simulator logs **cannot** start, end, or extend an episode.

---

## Command catalogue

Stored in `librehack/server/commands.json` (create from `commands.example.json`).  
Indexed in a local **Chroma** vector collection for retrieval during planning.

| Command ID | Description | `autonomous_allowed` |
|---|---|---|
| `SET_TEMP` | Set simulated temperature (bench setup only) | ✗ |
| `COOL_TARGET` | Activate cooling toward target °C | ✓ |
| `DEFROST_TARGET` | Activate defrost heater toward target °C | ✓ |
| `DEFROST_OFF` | Stop defrost heating | ✓ |
| `FAN_TARGET` | Activate circulation fan toward target °C | ✓ |
| `FAN_OFF` | Stop circulation fan | ✓ |
| `DOOR_OPEN` | Open simulated door (temperature drifts to ambient) | ✓ |
| `DOOR_CLOSE` | Close simulated door | ✓ |
| `SHUTDOWN` | Enter shutdown mode, target −6.7 °C | ✓ |

---

## Setup

### Prerequisites

- **Hardware:** ESP32 DevKit, two DS18B20 sensors, USB data cable
- **Host PC:** Windows, Docker Desktop with NVIDIA GPU support, Python 3, internet (for Cloudflare tunnel)

### 1. Start the host server

```powershell
cd librehack/server

# First time: start vLLM (downloads Qwen3-8B model)
docker compose up -d

# Install emergency path dependencies (once)
py -3 -m pip install -r requirements-emergency.txt
py -3 init_command_vectors.py

# Start server + Cloudflare tunnel + Prometheus
share-chat.cmd          # leave this terminal open
```

The terminal prints the tunnel URL: `https://NAME.trycloudflare.com#KEY`  
→ `TUNNEL_HOST = NAME.trycloudflare.com` (no `https://`)  
→ `GUARDIAN_API_KEY = KEY` (no `#`)

### 2. Configure the ESP32

Edit `TempTriggerQwen/config.h`:

```cpp
static const char WIFI_SSID[]        = "your-network";
static const char WIFI_PASSWORD[]    = "your-password";
static const char TUNNEL_HOST[]      = "NAME.trycloudflare.com";
static const char GUARDIAN_API_KEY[] = "KEY";
```

### 3. Install Arduino IDE & board support

1. Install **Arduino IDE 2.x**.
2. Add Espressif board URL in **File › Preferences**:  
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. Install **esp32 by Espressif Systems** (3.3.13+) via Boards Manager.
4. Install libraries via Library Manager: **ArduinoJson 6.21.x**, **OneWire**, **DallasTemperature**.
5. Copy `librehack/` into `Documents\Arduino\libraries\QwenChatClient`.

### 4. Upload & run

1. Open `TempTriggerQwen/TempTriggerQwen.ino` in Arduino IDE.
2. Select **ESP32 Dev Module** and the correct COM port.
3. Click **Upload**.
4. Open Serial Monitor at **115200 baud**.

---

## Monitoring

| URL | Service |
|---|---|
| `http://127.0.0.1:9090` | Prometheus (started by `share-chat.cmd`) |
| `http://127.0.0.1:9091` | Prometheus (offline-guardian Docker stack) |
| `http://127.0.0.1:3001` | Grafana — `admin` / `admin` |
| `http://127.0.0.1:9094` | Alertmanager |

Useful PromQL queries:
```promql
fridge_temperature_c
fridge_simulator_actuator_active
fridge_device_events_total
fridge_server_tasks_total
fridge_operating_mode
```

After three consecutive readings below 30 °C the server generates a **recovery graph** (PNG + SVG) under `.tools/episode_graphs/`. Episode logs are written to `.tools/episode_logs/<episode-id>.jsonl`.

Optional email report: configure `emergency.email_report` in `server/network_config.json`.

---

## Security notes

- The guardian bearer key grants prompt access to the host model — keep it private.
- The tunnel URL and key change on every restart; update `config.h` after a restart.
- Never commit `network_config.json`, `server/.tools/`, Wi-Fi credentials, or model files.
- The LLM operates in a supervisory/advisory layer only. The independent guardian threshold check on the ESP32 and the server-side policy/dispatch validation are the safety layers.
- All LLM output is validated against the local command catalogue and device-compiled allowlist before execution. The ESP32 never executes raw model text.
- Fridge event logs are treated as untrusted data and are never added to the vector database.

---

## Troubleshooting

| Symptom | Fix |
|---|---|
| `401 Unauthorized` | Key missing or stale. Copy the text after `#` from the current tunnel link. |
| `[Emergency WSS] Upgrade rejected` | Confirm emergency mode is enabled, key matches, tunnel is running, `TUNNEL_HOST` has no `https://` or `#`. |
| `[Emergency WSS] TLS connection failed` | Confirm ESP32 internet access; use Arduino-ESP32 core 3.x. |
| No COM port | Use a data-capable USB cable; install CP210x or CH340 driver. |
| Model unavailable | Run `docker compose logs -f vllm` from `librehack/server`; check `http://127.0.0.1:8000/v1/models`. |

---

## References

- [NIST SP 800-82 Rev. 3 — OT Security](https://csrc.nist.gov/pubs/sp/800/82/r3/final)
- [OWASP LLM01:2026 — Prompt Injection](https://genai.owasp.org/llm2026/llm012026-prompt-injection/)
- [vLLM Structured Outputs](https://docs.vllm.ai/en/latest/features/structured_outputs/)
- [Espressif Arduino-ESP32](https://espressif.github.io/arduino-esp32/)
