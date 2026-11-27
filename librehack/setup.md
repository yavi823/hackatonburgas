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

## Troubleshooting

- **401 Unauthorized:** the key is missing, incorrect, or from an older tunnel session. Copy the current text after `#` from the host's link file.
- **`HTTPS request failed; see Serial Monitor for [Qwen HTTPS] details`:** read the preceding `[Qwen HTTPS]` line for the TLS/HTTP error or buffer size. `TUNNEL_HOST` must be just the DNS host (no `https://`, slash, or `#`); `SHARE_TOKEN` is only the value after `#` from the same currently running tunnel.
- **Connection/TLS error:** confirm the tunnel is still running, the host is correct, the ESP32 has internet access, and Arduino-ESP32 core 3.x is installed.
- **No COM port:** try a USB data cable and install the USB-to-serial driver for the DevKit.
- **Server reports model unavailable:** check that vLLM is ready with `docker compose logs -f vllm` from `librehack/server` or query `http://127.0.0.1:8000/v1/models` on the host.
- **Long wait:** model inference happens on the host PC; the ESP32 only sends the prompt and receives the answer. The server rate limit is six requests per minute.
