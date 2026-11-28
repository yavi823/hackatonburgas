#include "qwen_esp32_transport.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <stdio.h>

static int https_post(void *context, const char *host, const char *path,
                      const char *token, const char *body, size_t body_length,
                      int *http_status, char *response, size_t response_capacity,
                      size_t *response_length) {
  (void)context;
  if (WiFi.status() != WL_CONNECTED || !http_status || !response ||
      response_capacity < 2 || !response_length) return -1;

  char url[QWEN_HOST_CAP + 24];
  char authorization[QWEN_TOKEN_CAP + 16];
  int n = snprintf(url, sizeof(url), "https://%s%s", host, path);
  if (n <= 0 || (size_t)n >= sizeof(url)) return -1;
  n = snprintf(authorization, sizeof(authorization), "Bearer %s", token);
  if (n <= 0 || (size_t)n >= sizeof(authorization)) return -1;

  WiFiClientSecure tls;
  tls.setHandshakeTimeout(15);
  tls.useBuiltinCACertBundle();  // Verify the server certificate; do not disable TLS checks.
  HTTPClient http;
  http.setConnectTimeout(15000);
  http.setTimeout(45000);
  if (!http.begin(tls, url)) return -1;
  http.addHeader("Authorization", authorization);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Accept", "application/json");

  const int status = http.POST((uint8_t *)body, body_length);
  *http_status = status;
  if (status <= 0) {
    http.end();
    return -1;
  }

  WiFiClient *stream = http.getStreamPtr();
  const int content_length = http.getSize();
  if (content_length >= 0 && (size_t)content_length >= response_capacity) {
    http.end();
    return -1;
  }

  size_t used = 0;
  const uint32_t start = millis();
  while ((http.connected() || stream->available()) && (uint32_t)(millis() - start) < 45000) {
    while (stream->available()) {
      if (used + 1 >= response_capacity) {
        http.end();
        return -1;
      }
      const int value = stream->read();
      if (value < 0) break;
      response[used++] = (char)value;
    }
    if (content_length >= 0 && used >= (size_t)content_length) break;
    delay(2);
  }
  if (content_length >= 0 && used != (size_t)content_length) {
    http.end();
    return -1;
  }
  response[used] = '\0';
  *response_length = used;
  http.end();
  return 0;
}

int qwen_esp32_setup(qwen_client_t *client, const char *host, const char *share_token) {
  return qwen_client_setup(client, host, share_token, https_post, NULL);
}
