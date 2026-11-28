#include "emergency_stream.h"

#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <esp_system.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const size_t RX_CAPACITY = 8192;
static const size_t TX_CAPACITY = 5000;
static WiFiClientSecure g_stream;
static uint8_t g_rx[RX_CAPACITY];
static size_t g_rx_used = 0;
static uint32_t g_last_ping_ms = 0;

static char *find_header_ci(char *text, const char *header) {
  const size_t length = strlen(header);
  for (char *cursor = text; *cursor; ++cursor) {
    if (strncasecmp(cursor, header, length) == 0) return cursor;
  }
  return nullptr;
}

static bool write_all(const uint8_t *data, size_t length) {
  size_t sent = 0;
  while (sent < length) {
    const size_t count = g_stream.write(data + sent, length - sent);
    if (count == 0) return false;
    sent += count;
  }
  return true;
}

static bool send_frame(uint8_t opcode, const uint8_t *payload, size_t length) {
  if (!g_stream.connected() || length > TX_CAPACITY) return false;
  uint8_t header[14];
  size_t header_length = 0;
  header[header_length++] = (uint8_t)(0x80 | (opcode & 0x0F));
  if (length < 126) {
    header[header_length++] = (uint8_t)(0x80 | length);
  } else if (length <= 0xFFFF) {
    header[header_length++] = 0x80 | 126;
    header[header_length++] = (uint8_t)(length >> 8);
    header[header_length++] = (uint8_t)length;
  } else {
    header[header_length++] = 0x80 | 127;
    for (int shift = 56; shift >= 0; shift -= 8) {
      header[header_length++] = (uint8_t)(((uint64_t)length) >> shift);
    }
  }
  const uint32_t random_mask = esp_random();
  uint8_t mask[4] = {
    (uint8_t)(random_mask >> 24), (uint8_t)(random_mask >> 16),
    (uint8_t)(random_mask >> 8), (uint8_t)random_mask
  };
  memcpy(header + header_length, mask, sizeof(mask));
  header_length += sizeof(mask);
  if (!write_all(header, header_length)) return false;

  uint8_t chunk[256];
  size_t offset = 0;
  while (offset < length) {
    const size_t count = (length - offset > sizeof(chunk)) ? sizeof(chunk) : length - offset;
    for (size_t index = 0; index < count; ++index) {
      chunk[index] = payload[offset + index] ^ mask[(offset + index) & 3];
    }
    if (!write_all(chunk, count)) return false;
    offset += count;
  }
  return true;
}

static bool wait_for_headers(char *headers, size_t capacity) {
  size_t used = 0;
  const uint32_t start = millis();
  while (g_stream.connected() && (uint32_t)(millis() - start) < 10000 && used + 1 < capacity) {
    if (!g_stream.available()) {
      delay(1);
      continue;
    }
    const int value = g_stream.read();
    if (value < 0) continue;
    headers[used++] = (char)value;
    headers[used] = '\0';
    if (used >= 4 && memcmp(headers + used - 4, "\r\n\r\n", 4) == 0) return true;
  }
  return false;
}

bool emergency_stream_connect(const char *host, const char *bearer_token) {
  if (!host || !host[0] || !bearer_token || !bearer_token[0] ||
      strstr(host, "://") || strchr(host, '/') || strchr(host, '#') ||
      strchr(host, '\r') || strchr(host, '\n') ||
      strchr(bearer_token, '\r') || strchr(bearer_token, '\n')) return false;
  emergency_stream_disconnect();
  g_stream.setHandshakeTimeout(8);
  g_stream.setTimeout(10);
  g_stream.useBuiltinCACertBundle();  // Validate Cloudflare's TLS certificate.
  if (!g_stream.connect(host, 443)) {
    Serial.println("[Emergency WSS] TLS connection failed.");
    return false;
  }

  uint8_t nonce[16];
  char client_key[32];
  esp_fill_random(nonce, sizeof(nonce));
  size_t client_key_length = 0;
  if (mbedtls_base64_encode((uint8_t *)client_key, sizeof(client_key), &client_key_length,
                            nonce, sizeof(nonce)) != 0 || client_key_length >= sizeof(client_key)) {
    emergency_stream_disconnect();
    return false;
  }
  client_key[client_key_length] = '\0';
  g_stream.printf(
      "GET /api/emergency/stream HTTP/1.1\r\n"
      "Host: %s\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Key: %s\r\n"
      "Sec-WebSocket-Version: 13\r\n"
      "Authorization: Bearer %s\r\n"
      "User-Agent: QwenEmergencyESP32\r\n\r\n",
      host, client_key, bearer_token);

  char headers[2048];
  if (!wait_for_headers(headers, sizeof(headers)) || strncmp(headers, "HTTP/1.1 101", 12) != 0 ||
      (headers[12] != ' ' && headers[12] != '\r')) {
    Serial.println("[Emergency WSS] Upgrade rejected or timed out; check host/key/server logs.");
    emergency_stream_disconnect();
    return false;
  }
  char *accept_header = find_header_ci(headers, "Sec-WebSocket-Accept:");
  if (!accept_header) {
    Serial.println("[Emergency WSS] Server response omitted Sec-WebSocket-Accept.");
    emergency_stream_disconnect();
    return false;
  }
  accept_header += strlen("Sec-WebSocket-Accept:");
  while (*accept_header == ' ' || *accept_header == '\t') ++accept_header;
  char *accept_end = strstr(accept_header, "\r\n");
  if (!accept_end) {
    emergency_stream_disconnect();
    return false;
  }
  *accept_end = '\0';

  char challenge[96];
  const int challenge_size = snprintf(challenge, sizeof(challenge),
      "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", client_key);
  uint8_t digest[20];
  char expected_accept[32];
  size_t expected_length = 0;
  if (challenge_size <= 0 || (size_t)challenge_size >= sizeof(challenge) ||
      mbedtls_sha1((const uint8_t *)challenge, (size_t)challenge_size, digest) != 0 ||
      mbedtls_base64_encode((uint8_t *)expected_accept, sizeof(expected_accept), &expected_length,
                            digest, sizeof(digest)) != 0 || expected_length >= sizeof(expected_accept)) {
    emergency_stream_disconnect();
    return false;
  }
  expected_accept[expected_length] = '\0';
  if (strcmp(accept_header, expected_accept) != 0) {
    Serial.println("[Emergency WSS] WebSocket handshake verification failed.");
    emergency_stream_disconnect();
    return false;
  }

  g_rx_used = 0;
  g_last_ping_ms = millis();
  Serial.println("[Emergency WSS] Authenticated command stream connected.");
  return true;
}

void emergency_stream_disconnect(void) {
  g_stream.stop();
  g_rx_used = 0;
}

bool emergency_stream_connected(void) {
  return g_stream.connected();
}

bool emergency_stream_send_json(const char *json) {
  if (!json) return false;
  const size_t length = strlen(json);
  return send_frame(0x1, (const uint8_t *)json, length);
}

static void consume_rx(size_t count) {
  if (count >= g_rx_used) {
    g_rx_used = 0;
    return;
  }
  memmove(g_rx, g_rx + count, g_rx_used - count);
  g_rx_used -= count;
}

void emergency_stream_poll(emergency_stream_message_fn on_message) {
  if (!g_stream.connected()) return;
  const int available = g_stream.available();
  if (available > 0) {
    const size_t room = sizeof(g_rx) - g_rx_used;
    if (room == 0) {
      Serial.println("[Emergency WSS] Incoming frame buffer full; closing stream.");
      emergency_stream_disconnect();
      return;
    }
    const size_t count = (size_t)available < room ? (size_t)available : room;
    const int received = g_stream.read(g_rx + g_rx_used, count);
    if (received > 0) g_rx_used += (size_t)received;
  }

  while (g_rx_used >= 2) {
    const uint8_t first = g_rx[0];
    const uint8_t second = g_rx[1];
    const uint8_t opcode = first & 0x0F;
    const bool masked = (second & 0x80) != 0;
    uint64_t length = second & 0x7F;
    size_t offset = 2;
    if ((first & 0x70) || !(first & 0x80)) {
      emergency_stream_disconnect();
      return;
    }
    if (length == 126) {
      if (g_rx_used < 4) return;
      length = ((uint16_t)g_rx[2] << 8) | g_rx[3];
      offset = 4;
    } else if (length == 127) {
      if (g_rx_used < 10) return;
      length = 0;
      for (size_t i = 2; i < 10; ++i) length = (length << 8) | g_rx[i];
      offset = 10;
    }
    if (masked || length > sizeof(g_rx) - 14 || (opcode >= 0x8 && length > 125)) {
      Serial.println("[Emergency WSS] Invalid or oversized server frame.");
      emergency_stream_disconnect();
      return;
    }
    if (g_rx_used < offset + (size_t)length) return;
    if (opcode == 0x1 && on_message) {
      g_rx[offset + length] = '\0';
      on_message((const char *)(g_rx + offset), (size_t)length);
    } else if (opcode == 0x9) {
      if (!send_frame(0xA, g_rx + offset, (size_t)length)) {
        emergency_stream_disconnect();
        return;
      }
    } else if (opcode == 0x8) {
      emergency_stream_disconnect();
      return;
    } else if (opcode != 0xA) {
      emergency_stream_disconnect();
      return;
    }
    consume_rx(offset + (size_t)length);
  }

  if ((uint32_t)(millis() - g_last_ping_ms) >= 25000) {
    if (!send_frame(0x9, nullptr, 0)) emergency_stream_disconnect();
    g_last_ping_ms = millis();
  }
}
