# Setup: Qwen ESP32 client

This setup connects an ESP32 DevKit to the Qwen model on the host PC through a temporary Cloudflare HTTPS tunnel. The ESP32 sends HTTPS requests with a bearer key; it does not open a browser or use Cloudflare's browser login flow.

## 1. Start the Qwen API and tunnel on the host PC

The host needs Windows, Docker Desktop with NVIDIA GPU support, an NVIDIA GPU with enough VRAM for the configured model, Python 3, and internet access for the outgoing Cloudflare tunnel.

1. From this repository, open `librehack/server`.
2. If the host does not already have the Qwen service, run `docker compose up -d`. The first start downloads the vLLM container and model. If it already has a `qwen3-vllm` container, `share-chat.cmd` starts that container instead of creating a duplicate.
3. Run `install-cloudflared.cmd` once, then run `share-chat.cmd` and leave its terminal open. The window prints the temporary full link and the link is stored locally at `server/.tools/private-share-link.txt`.
4. From that full link, copy the host and key separately. For `https://NAME.trycloudflare.com#KEY`, set `TUNNEL_HOST` to `NAME.trycloudflare.com` and `SHARE_TOKEN` to `KEY`.

The tunnel URL and key change whenever the share is restarted. Update the sketch with the new values after a restart. Keep the key private; possession of it allows prompts to be sent to the host model. Prompts pass through Cloudflare. The tunnel requires outbound internet connectivity but no router port forwarding or inbound Windows Firewall rule.

If the host's Qwen OpenAI-compatible API is already running at `http://127.0.0.1:8000/v1`, you can skip the bundled `docker compose up -d`; `share-chat.cmd` will reuse a running `qwen3-vllm` container. For another container name/API address, edit `server/network_config.json` (copy `network_config.example.json` first) and update the model configuration as needed.

## 2. Install ESP32 board support in Arduino IDE

1. Install Arduino IDE 2.x.
2. Open **File > Preferences**. Add this Espressif stable board manager URL under **Additional Boards Manager URLs**:

   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`

3. Open **Tools > Board > Boards Manager**, search for **esp32**, and install **esp32 by Espressif Systems**. Arduino-ESP32 3.3.13 was used to compile these examples; the 3.x series provides `WiFiClientSecure::useBuiltinCACertBundle()` for verified TLS.
4. Connect the ESP32 DevKit to the computer with a data-capable USB cable. Install the board's USB-to-serial driver if Windows does not show a COM port. Common chips are CP210x and CH340.

## 3. Install this library and configure the sample sketch

1. Copy this repository's `librehack` folder into the Arduino sketchbook's `libraries` folder, naming the copied folder `QwenChatClient`. The usual Windows path is `Documents\Arduino\libraries\QwenChatClient`; check **File > Preferences > Sketchbook location** if yours differs. Restart Arduino IDE.
2. Open **File > Examples > QwenChatClient > QwenSampleRequest**. Alternatively, open `examples/QwenSampleRequest/QwenSampleRequest.ino` from this folder.
3. In that sketch, set `WIFI_SSID` and `WIFI_PASSWORD` to a 2.4 GHz Wi-Fi network the ESP32 can join. Set `TUNNEL_HOST` and `SHARE_TOKEN` from the currently running full tunnel link. Do not include `https://` or `#` in those two values.
4. In **Tools**, select the connected ESP32 DevKit board (commonly **ESP32 Dev Module**) and its COM port. Keep the upload speed at the board default if uploads fail.
5. Click **Verify**, then **Upload**. Open **Tools > Serial Monitor**, set baud to **115200**, and press the ESP32 reset button if needed.

The sample sends one prompt once after boot, creates a server-side chat, and prints the model response in Serial Monitor. Reset the board to send the sample again. The `QwenSerialChat` example lets you type prompts; it supports `/new`, `/reset`, and `/help`.

## 4. Reuse the C API from another sketch

After connecting Wi-Fi, initialize the client once and reuse it:

```cpp
qwen_client_t client;
char chat_id[QWEN_CHAT_ID_CAP];
char answer[3072];

qwen_esp32_setup(&client, TUNNEL_HOST, SHARE_TOKEN);
qwen_client_set_max_tokens(&client, 96);
qwen_chat_create(&client, chat_id, sizeof(chat_id));
qwen_chat_send(&client, chat_id, "Your prompt", answer, sizeof(answer));
Serial.println(answer);
// Later: qwen_chat_send(...) for another turn, or qwen_chat_reset(...).
```

Check each function's return code before using its output. On failure, print `qwen_client_last_status(&client)` and `qwen_client_error(&client)`. The C layer uses bounded buffers; the HTTPS/TLS layer uses the ESP32 certificate bundle, which consumes flash space. Reply length is limited on the server to keep transfers manageable.

## 5. Emergency agent and same-board fridge simulator

Emergency mode is enabled by default in `network_config.example.json`. For this prototype, one ESP32 runs the `TempTriggerQwen` sketch as both the guardian and the fridge simulator. Its two independent DS18B20 readings are authoritative for the **30 °C** threshold; the simulator temperature, mode, and command events are separate, untrusted context. The ESP sends a combined telemetry snapshot every **10 seconds even while idle**, so Prometheus has live temperature data; it sends immediately on alert/recovery transitions too. The planner creates an emergency session only when a guardian sensor reaches 30 °C, and retains it for **120 seconds** after readings return below 30 °C. A renewed breach during that window resumes the same episode. The model planner runs asynchronously on the server. The ESP32 keeps an authenticated outbound WSS connection open; the server pushes a task as soon as planning finishes, and the ESP32 executes it from its regular receive loop. The server dispatches tasks only while the guardian remains at or above 30 °C.

This path runs only the repository's **simulator**. Catalog IDs map to compiled Arduino functions, including `SET_TEMP` (bench setup only), `COOL_TARGET`, `DEFROST_TARGET`, `DEFROST_OFF`, `FAN_TARGET`, `FAN_OFF`, `DOOR_OPEN`, `DOOR_CLOSE`, and `SHUTDOWN`. The simulator starts with its circulation fan on. GPIO26 is HIGH while `fan_active` is true and LOW when the fan is off; commands that stop or replace fan mode update the pin immediately. The server sends only catalog IDs and typed parameters; the ESP32 has its own switch/allowlist and bounds. Each task has a short expiry, is persisted by task ID before execution, and is acknowledged; duplicate deliveries are acknowledged without running the command again. These commands control the simulator state/outputs and do not drive real refrigeration hardware.

At boot, the sketch invokes the same compiled `SET_TEMP` command handler used for server tasks, with `FRIDGE_BOOT_TEMP_C = 32.0`, then enables the default circulation fan. The red indicator on **GPIO27** is also the digital output for the **simulated fridge temperature**: HIGH at or above 30 °C, LOW below 30 °C. The fan state is output on **GPIO26**: HIGH while on, LOW while off. The critical LED threshold is tied directly to `TEMP_THRESHOLD_C`, so the red output and alert transition stay aligned.

1. Install the optional local vector dependency in `server`:

   ```powershell
   py -3 -m pip install -r requirements-emergency.txt
   py -3 init_command_vectors.py
   ```

   This creates `commands.json` and `playbooks.json` from their checked-in examples, then indexes the command schemas and curated simulator symptom/action playbooks in a persistent Chroma index under the ignored `.tools` folder. The small documents use local feature hashing, so setup does not download an embedding model. Live fridge event logs are never indexed; they are only passed as untrusted, bounded context for each current plan.

2. For the public simulator demo, the example server config and `TempTriggerQwen/config.h` already share the demo guardian key `QwenFridgeDemo-2026!`; emergency mode is enabled. The same-board flow does not require `fridge_key`. For any non-demo deployment, replace the demo key with a private random value in both files. Leave `command_profile` as `ledcontroller_sim_v1` and `dispatch_enabled` as `true`.

3. Restart `wifi_chat.py` (or `share-chat.cmd`) so it loads the emergency configuration. The combined board uses `GET /api/emergency/stream` with a WSS upgrade and guardian bearer key. The legacy `POST /api/emergency/telemetry`, `/next`, and `/ack` endpoints remain available for HTTP clients; `/api/emergency/status` remains available for status checks.

   The sketch opens one authenticated, certificate-verified WSS connection to `/api/emergency/stream` using the same Cloudflare hostname and guardian key. It sends combined telemetry and acknowledgements over that connection, and receives pushed task messages over it. No second tunnel hostname or port is needed. One telemetry message contains both data sources, with a shared boot ID and sequence:

   ```json
   {"type":"telemetry","data":{"guardian_id":"guardian-01","fridge_id":"fridge-01","boot_id":"boot-unique-id","seq":1,"temperature_c":30.4,"sensors_c":[30.4,29.8],"fridge_temperature_c":22.5,"mode":"cooling","events":[{"event_id":"4","command_id":"COOL_TARGET","result":"executed","detail":"target_c=4.00"}]}}
   ```

   `events` contains recent command and serial-console events accumulated by the board's event ring. `detail` is untrusted text; the server treats it as data, never instructions. The server keeps bounded episode history and passes it beside the authoritative guardian sensor snapshot to the model. The event ring is finite, so the board reports new events as it logs them and the server retains the bounded session record.

4. Install **ArduinoJson 6.21.x**, OneWire, and DallasTemperature from Arduino IDE Library Manager. Open `TempTriggerQwen/TempTriggerQwen.ino` in Arduino IDE and upload it to the ESP32 DevKit. The demo guardian key and currently running tunnel hostname are prefilled in `TempTriggerQwen/config.h`; set only the Wi-Fi SSID/password for the network used by the board. The hostname changes whenever the temporary tunnel is restarted, so update `TUNNEL_HOST` if that happens. The same board contains the fridge simulator functions; no second ESP32 is needed. Task execution and telemetry appear in Serial Monitor at **115200 baud**.

The ESP32 initiates WSS over outbound Wi-Fi and keeps that bidirectional connection open. Commands are pushed as soon as the model planner queues them; the stream reconnects after a tunnel or network interruption. Sensor/fridge telemetry is sent together every 10 seconds while idle or active and immediately at threshold/recovery transitions. Sequence numbers are persisted in the ignored `.tools/emergency_state.sqlite3` database, so a server restart does not reset replay checks. In Arduino Serial Monitor, temperature scans start with `[TEMP SCAN ...]`, simulator status with `[FRIDGE STATUS ...]`, and every recorded action has its own `[FRIDGE EVENT #NNNN ...]` line with command ID, result, and detail.

The sketch uses the ESP32's built-in clock, synchronizes it over Wi-Fi using `pool.ntp.org` and `time.cloudflare.com`, and formats Serial Monitor timestamps in Bulgarian local time (`Europe/Sofia`, including the EET/EEST seasonal offset); no external RTC module is required. Until NTP syncs, Serial Monitor and event payloads show `BG=unsynced` plus the ESP32 uptime in milliseconds. Each server-side episode record also has the host's receive timestamp, so it remains timestamped even if the board clock has not synchronized yet. Allow the ESP32 network to reach an NTP server for absolute device timestamps. `share-chat.cmd` starts the local server and tunnel; leave its terminal open. The local guardian threshold check runs on the ESP32, but this simulator does not provide a physical refrigeration safety controller or actuator.

The `share-chat.cmd` terminal shows live `[emergency ...]` records: `telemetry_received` includes guardian readings and untrusted fridge events; `vector_context_retrieved` lists the playbooks and command candidates selected from Chroma; `planner_context_sent_to_model` shows the exact system/user context sent to Qwen; `planner_decision` or `planner_decision_discarded` shows the validated result and any queued task; `task_pushed_to_esp32` appears only after the WSS send succeeds; and `task_acknowledged` records the ESP32 result. Event strings are JSON-escaped in terminal logs so control characters cannot alter the display. Logs include device telemetry and event details, but never authentication keys.

### Prometheus metrics, fridge event journal, and recovery graph

`share-chat.cmd` also starts Prometheus on the host loopback interface at `http://127.0.0.1:9090`. On its first run, `remote_share.py` downloads the official Prometheus Windows x64 release into the ignored `server/.tools` directory and installs the Python monitoring dependencies (including Matplotlib) into the exact Python interpreter used by the launcher. Prometheus scrapes the authenticated local `/metrics` endpoint every 5 seconds; its scrape credential is generated for that run and stored locally. The metrics endpoint is bearer-protected while the Cloudflare share is running, and Prometheus itself is not exposed through the tunnel. Prometheus retains 7 days of local time series.

Open `http://127.0.0.1:9090/graph` on the host to inspect metrics. Useful PromQL examples:

```promql
fridge_temperature_c
fridge_simulator_actuator_active
fridge_device_events_total
fridge_server_tasks_total
fridge_operating_mode
```

Every accepted 10-second ESP32 report records all guardian sensor readings, fridge simulator temperature and mode, cooler/defrost-heater/fan/door/shutdown states, and newly accepted device command events. Planner decisions, retrieved playbook context, queued/pushed tasks, and device acknowledgements are included in `.tools/episode_logs/<episode-id>.jsonl` during an emergency episode.

After three consecutive reports confirm both temperatures are below 30 °C and the simulator is in `IDLE` or `COOLING`, the server closes that recovery graph segment. Matplotlib writes both PNG and SVG graphs under `.tools/episode_graphs/`; the server terminal prints their paths and a compact guardian-temperature sparkline. When the complete episode session ends (after the 120-second memory window), it writes a combined graph spanning the episode and its recovery. If Prometheus has not started or has no samples yet, the graph is rendered from accepted ESP32 telemetry. A renewed breach during the memory window starts another graph segment in the same episode.

To email the final combined graph, edit the ignored local file `server/network_config.json` under `emergency.email_report`. Set `enabled` to `true`, enter `to_email` and `from_email`, and configure `smtp_host`, `smtp_port`, `smtp_username`, and `smtp_password`. For Gmail, use `smtp.gmail.com`, port `587`, and an app password (not the normal account password). Port `465` uses implicit TLS. The SMTP account must be allowed to send mail. When the episode session ends, the server emails the graph embedded in the message and attached as PNG and SVG. Delivery status or errors appear in the server terminal and episode JSONL. Keep SMTP credentials in the ignored local config; do not put them in the checked-in example or share link. These readings describe the simulated fridge, not a safety-certified refrigeration controller.
## Troubleshooting

- **401 Unauthorized:** the key is missing, incorrect, or from an older tunnel session. Copy the current text after `#` from the host's link file.
- **`[Emergency WSS] Upgrade rejected`:** confirm emergency mode is enabled, the configured guardian key matches, the tunnel host is just the DNS host (no `https://`, slash, or `#`), and the tunnel is still running.
- **`[Emergency WSS] TLS connection failed`:** confirm ESP32 internet access and Arduino-ESP32 core 3.x certificate-bundle support; TLS verification stays enabled.
- **No COM port:** try a USB data cable and install the USB-to-serial driver for the DevKit.
- **Server reports model unavailable:** check that vLLM is ready with `docker compose logs -f vllm` from `librehack/server` or query `http://127.0.0.1:8000/v1/models` on the host.
- **Long wait:** model inference happens on the host PC; the ESP32 only sends the prompt and receives the answer. The server rate limit is six requests per minute.
