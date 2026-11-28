#include "qwen_esp32_transport.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <stdio.h>
#include <string.h>

static int https_post(void *context, const char *host, const char *path,
                      const char *token, const char *body, size_t body_length,
                      int *http_status, char *response, size_t response_capacity,
                      size_t *response_length) {
  (void)context;
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("[Qwen HTTPS] Wi-Fi is not connected (status %d).\n", (int)WiFi.status());
    return -1;
  }
  if (!http_status || !response || response_capacity < 2 || !response_length) {
    Serial.println("[Qwen HTTPS] Invalid or too-small response buffer.");
    return -1;
  }

  char url[QWEN_HOST_CAP + 24];
  char authorization[QWEN_TOKEN_CAP + 16];
  int n = snprintf(url, sizeof(url), "https://%s%s", host, path);
  if (n <= 0 || (size_t)n >= sizeof(url)) {
    Serial.println("[Qwen HTTPS] Host/path is too long.");
    return -1;
  }
  if (strstr(host, "://") || strchr(host, '/') || strchr(host, '#')) {
    Serial.println("[Qwen HTTPS] TUNNEL_HOST must be only the hostname, without https://, path, or #token.");
    return -1;
  }
  n = snprintf(authorization, sizeof(authorization), "Bearer %s", token);
  if (n <= 0 || (size_t)n >= sizeof(authorization)) {
    Serial.println("[Qwen HTTPS] Share token is too long.");
    return -1;
  }

  WiFiClientSecure tls;
  const bool emergency_request = strncmp(path, "/api/emergency/", 15) == 0;
  tls.setHandshakeTimeout(emergency_request ? 8 : 15);
  tls.useBuiltinCACertBundle();  // Verify the server certificate; do not disable TLS checks.
  HTTPClient http;
  http.setConnectTimeout(emergency_request ? 5000 : 15000);
  http.setTimeout(emergency_request ? 10000 : 45000);
  if (!http.begin(tls, url)) {
    Serial.println("[Qwen HTTPS] HTTPClient could not parse/start the URL. Check TUNNEL_HOST.");
    return -1;
  }
  http.addHeader("Authorization", authorization);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Accept", "application/json");

  const int status = http.POST((uint8_t *)body, body_length);
  *http_status = status;
  if (status <= 0) {
    char tls_error[128] = "no TLS detail";
    tls.lastError(tls_error, sizeof(tls_error));
    Serial.printf("[Qwen HTTPS] POST to %s%s failed (%d: %s); TLS detail: %s\n",
                  host, path, status, http.errorToString(status).c_str(), tls_error);
    http.end();
    return -1;
  }

  WiFiClient *stream = http.getStreamPtr();
  const int content_length = http.getSize();
  if (content_length >= 0 && (size_t)content_length >= response_capacity) {
    Serial.printf("[Qwen HTTPS] HTTP %d response is %d bytes; buffer holds %u.\n",
                  status, content_length, (unsigned)response_capacity);
    http.end();
    return -1;
  }

  size_t used = 0;
  const uint32_t start = millis();
  while ((http.connected() || stream->available()) && (uint32_t)(millis() - start) < 45000) {
    while (stream->available()) {
      if (used + 1 >= response_capacity) {
        Serial.printf("[Qwen HTTPS] HTTP %d response exceeded the %u-byte buffer.\n",
                      status, (unsigned)response_capacity);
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
    Serial.printf("[Qwen HTTPS] Incomplete HTTP %d response: received %u of %d bytes.\n",
                  status, (unsigned)used, content_length);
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
