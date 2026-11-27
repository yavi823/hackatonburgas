# LibreHack Qwen ESP32 client

Arduino IDE library and examples for sending prompts from an ESP32 DevKit to the Qwen server running on the host PC.

## Arduino examples

- `examples/QwenSampleRequest/QwenSampleRequest.ino` sends one sample prompt after boot and prints the model reply to Serial Monitor.
- `examples/QwenSerialChat/QwenSerialChat.ino` provides a prompt/reply chat in Serial Monitor. Type `/new` for a separate conversation or `/reset` to clear the current one.
- `src/qwen_client.c` and `src/qwen_client.h` implement the reusable fixed-buffer C client. `src/qwen_esp32_transport.*` supplies HTTPS for ESP32.

Follow [setup.md](setup.md) for the host server, Arduino IDE, Wi-Fi and tunnel setup. The `server` directory contains the matching API/tunnel service and a Docker Compose file for the Qwen model. Do not commit Wi-Fi credentials, the share key, `server/network_config.json`, `.tools`, or model files.

The server only forwards text prompts to vLLM. It has no shell/tool access. Replies default to 96 tokens from the ESP32 client. HTTPS certificate validation is enabled through Arduino-ESP32's certificate bundle; no insecure TLS mode is used.
