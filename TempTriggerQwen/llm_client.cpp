#include "llm_client.h"

#include <Arduino.h>
#include "qwen_client.h"
#include "qwen_esp32_transport.h"

static qwen_client_t g_qwen;
static char g_chat_id[QWEN_CHAT_ID_CAP];
static char g_reply[3072];
static bool g_client_ready = false;
static bool g_chat_ready = false;

static bool ensure_chat_created() {
  if (g_chat_ready) {
    return true;
  }

  Serial.println("Creating chat...");
  if (qwen_chat_create(&g_qwen, g_chat_id, sizeof(g_chat_id)) != 0) {
    Serial.printf("Create failed (HTTP %d): %s\n",
                  qwen_client_last_status(&g_qwen),
                  qwen_client_error(&g_qwen));
    return false;
  }

  g_chat_ready = true;
  Serial.printf("Chat ID: %s\n", g_chat_id);
  return true;
}

bool llm_client_init(const char *host, const char *share_token, unsigned int max_tokens) {
  if (qwen_esp32_setup(&g_qwen, host, share_token) != 0) {
    Serial.println("Client setup failed; check the tunnel host and share key.");
    g_client_ready = false;
    return false;
  }

  qwen_client_set_max_tokens(&g_qwen, max_tokens);
  g_client_ready = true;
  g_chat_ready = false;

  return ensure_chat_created();
}

bool llm_client_send_prompt(const char *prompt) {
  if (!g_client_ready || prompt == nullptr) {
    Serial.println("LLM client is not initialized.");
    return false;
  }

  if (!ensure_chat_created()) {
    return false;
  }

  Serial.printf("Prompt: %s\n", prompt);
  Serial.println("Waiting for server response...");
  if (qwen_chat_send(&g_qwen, g_chat_id, prompt, g_reply, sizeof(g_reply)) != 0) {
    const int status = qwen_client_last_status(&g_qwen);
    Serial.printf("Request failed (HTTP %d): %s\n", status, qwen_client_error(&g_qwen));
    if (status == 404) {
      g_chat_ready = false;
    }
    return false;
  }

  Serial.println("\n----- Qwen response -----");
  Serial.println(g_reply);
  Serial.println("-------------------------");
  return true;
}
