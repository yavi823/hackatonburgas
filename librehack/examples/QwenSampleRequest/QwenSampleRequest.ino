/*
 * One-shot smoke test: sends one prompt after boot and prints the answer
 * in Arduino IDE's Serial Monitor. Configure the four values below first.
 */
#include <WiFi.h>
#include <qwen_client.h>
#include <qwen_esp32_transport.h>

static const char WIFI_SSID[] = "YOUR_WIFI_NAME";
static const char WIFI_PASSWORD[] = "YOUR_WIFI_PASSWORD";
static const char TUNNEL_HOST[] = "your-name.trycloudflare.com";
static const char SHARE_TOKEN[] = "paste-the-value-after-#-from-private-link";
static const char SAMPLE_PROMPT[] = "Reply with exactly: Arduino sample request succeeded.";

static qwen_client_t qwen;
static char chat_id[QWEN_CHAT_ID_CAP];
static char reply[3072];

static bool connect_wifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to Wi-Fi");
  const uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED && (uint32_t)(millis() - started) < 30000) {
    delay(500);
    Serial.print('.');
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("\nWi-Fi connection timed out.");
    return false;
  }
  Serial.printf("\nWi-Fi connected. ESP32 IP: %s\n", WiFi.localIP().toString().c_str());
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nQwen sample request starting");

  if (!connect_wifi()) return;
  if (qwen_esp32_setup(&qwen, TUNNEL_HOST, SHARE_TOKEN) != 0) {
    Serial.println("Client setup failed; check the tunnel host and share key.");
    return;
  }
  qwen_client_set_max_tokens(&qwen, 96);

  Serial.println("Creating chat...");
  if (qwen_chat_create(&qwen, chat_id, sizeof(chat_id)) != 0) {
    Serial.printf("Create failed (HTTP %d): %s\n", qwen_client_last_status(&qwen), qwen_client_error(&qwen));
    return;
  }
  Serial.printf("Chat ID: %s\n", chat_id);
  Serial.printf("Prompt: %s\n", SAMPLE_PROMPT);
  Serial.println("Waiting for server response...");
  if (qwen_chat_send(&qwen, chat_id, SAMPLE_PROMPT, reply, sizeof(reply)) != 0) {
    Serial.printf("Request failed (HTTP %d): %s\n", qwen_client_last_status(&qwen), qwen_client_error(&qwen));
    return;
  }
  Serial.println("\n----- Qwen response -----");
  Serial.println(reply);
  Serial.println("-------------------------");
}

void loop() {
  delay(1000);  // The sample request is intentionally sent only once per reset.
}
