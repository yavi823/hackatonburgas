/* Serial chat client. Configure the four values below before uploading. */
#include <WiFi.h>
#include <qwen_client.h>
#include <qwen_esp32_transport.h>
#include <string.h>

static const char WIFI_SSID[] = "YOUR_WIFI_NAME";
static const char WIFI_PASSWORD[] = "YOUR_WIFI_PASSWORD";
static const char TUNNEL_HOST[] = "your-name.trycloudflare.com";
static const char SHARE_TOKEN[] = "paste-the-value-after-#-from-private-link";

static qwen_client_t qwen;
static char chat_id[QWEN_CHAT_ID_CAP];
static char prompt[768];
static char reply[3072];
static size_t prompt_length = 0;
static bool ready = false;

static bool new_chat() {
  if (qwen_chat_create(&qwen, chat_id, sizeof(chat_id)) != 0) {
    Serial.printf("Create failed (HTTP %d): %s\n", qwen_client_last_status(&qwen), qwen_client_error(&qwen));
    ready = false;
    return false;
  }
  ready = true;
  Serial.printf("New chat: %s\n", chat_id);
  return true;
}

static void handle_prompt() {
  prompt[prompt_length] = '\0';
  if (prompt_length == 0) return;
  if (strcmp(prompt, "/new") == 0) {
    new_chat();
  } else if (strcmp(prompt, "/reset") == 0) {
    if (ready && qwen_chat_reset(&qwen, chat_id) == 0) Serial.println("Conversation cleared.");
    else new_chat();
  } else if (strcmp(prompt, "/help") == 0) {
    Serial.println("Enter a prompt. Commands: /new, /reset, /help");
  } else if (ready) {
    Serial.println("Waiting for Qwen...");
    if (qwen_chat_send(&qwen, chat_id, prompt, reply, sizeof(reply)) == 0) Serial.println(reply);
    else Serial.printf("Request failed (HTTP %d): %s\n", qwen_client_last_status(&qwen), qwen_client_error(&qwen));
  } else {
    Serial.println("No active chat. Try /new after checking your network settings.");
  }
  prompt_length = 0;
  prompt[0] = '\0';
  Serial.print("\n> ");
}

void setup() {
  Serial.begin(115200);
  delay(500);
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
    return;
  }
  Serial.printf("\nConnected: %s\n", WiFi.localIP().toString().c_str());
  if (qwen_esp32_setup(&qwen, TUNNEL_HOST, SHARE_TOKEN) != 0) {
    Serial.println("Client setup failed; check tunnel host and share key.");
    return;
  }
  qwen_client_set_max_tokens(&qwen, 96);
  new_chat();
  Serial.println("Type a prompt; /new starts a separate chat, /reset clears this chat.");
  Serial.print("> ");
}

void loop() {
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') handle_prompt();
    else if (prompt_length + 1 < sizeof(prompt)) prompt[prompt_length++] = c;
    else {
      Serial.println("\nPrompt too long (limit 767 bytes).");
      prompt_length = 0;
    }
  }
}
