#include "emergency_stream.h"
#include "SHA1.h"

#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <esp_system.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <strings.h>

static const size_t RX_CAPACITY = 8192;
static const size_t TX_CAPACITY = 5000;
static WiFiClientSecure g_stream;
static uint8_t g_rx[RX_CAPACITY];
static size_t g_rx_used = 0;
static uint32_t g_last_ping_ms = 0;

// ── Minimal base64 encoder (no external library needed) ───────────────────────
static const char B64_CHARS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t b64_encode(const uint8_t *src, size_t src_len, char *dst, size_t dst_cap) {
    size_t out = 0;
    for (size_t i = 0; i < src_len; i += 3) {
        uint8_t a = src[i];
        uint8_t b = (i+1 < src_len) ? src[i+1] : 0;
        uint8_t c = (i+2 < src_len) ? src[i+2] : 0;
        uint32_t triple = ((uint32_t)a << 16) | ((uint32_t)b << 8) | c;
        if (out + 4 >= dst_cap) return 0;  // buffer too small
        dst[out++] = B64_CHARS[(triple >> 18) & 0x3F];
        dst[out++] = B64_CHARS[(triple >> 12) & 0x3F];
        dst[out++] = (i+1 < src_len) ? B64_CHARS[(triple >> 6) & 0x3F] : '=';
        dst[out++] = (i+2 < src_len) ? B64_CHARS[triple & 0x3F] : '=';
    }
    dst[out] = '\0';
    return out;
}
// ─────────────────────────────────────────────────────────────────────────────

static char *find_header_ci(char *text, const char *header) {
    size_t len = strlen(header);
    for (char *c = text; *c; ++c) {
        if (strncasecmp(c, header, len) == 0) return c;
    }
    return nullptr;
}

static bool write_all(const uint8_t *data, size_t length) {
    size_t sent = 0;
    while (sent < length) {
        size_t cnt = g_stream.write(data + sent, length - sent);
        if (cnt == 0) return false;
        sent += cnt;
    }
    return true;
}

static bool send_frame(uint8_t opcode, const uint8_t *payload, size_t length) {
    if (!g_stream.connected() || length > TX_CAPACITY) return false;
    uint8_t header[14];
    size_t hl = 0;
    header[hl++] = 0x80 | (opcode & 0x0F);
    if (length < 126) {
        header[hl++] = 0x80 | length;
    } else if (length <= 0xFFFF) {
        header[hl++] = 0x80 | 126;
        header[hl++] = (length >> 8) & 0xFF;
        header[hl++] = length & 0xFF;
    } else {
        header[hl++] = 0x80 | 127;
        for (int s = 56; s >= 0; s -= 8) header[hl++] = (length >> s) & 0xFF;
    }
    uint32_t maskv = esp_random();
    uint8_t mask[4] = {(uint8_t)(maskv >> 24), (uint8_t)(maskv >> 16), (uint8_t)(maskv >> 8), (uint8_t)maskv};
    memcpy(header + hl, mask, 4);
    hl += 4;
    if (!write_all(header, hl)) return false;
    size_t offset = 0;
    uint8_t chunk[256];
    while (offset < length) {
        size_t cnt = (length - offset > sizeof(chunk)) ? sizeof(chunk) : (length - offset);
        for (size_t i = 0; i < cnt; ++i) chunk[i] = payload[offset + i] ^ mask[(offset + i) & 3];
        if (!write_all(chunk, cnt)) return false;
        offset += cnt;
    }
    return true;
}

static bool wait_for_headers(char *headers, size_t capacity) {
    size_t used = 0;
    uint32_t start = millis();
    while (g_stream.connected() && (millis() - start) < 10000 && used + 1 < capacity) {
        if (!g_stream.available()) { delay(1); continue; }
        int v = g_stream.read();
        if (v < 0) continue;
        headers[used++] = (char)v;
        headers[used] = '\0';
        if (used >= 4 && memcmp(headers + used - 4, "\r\n\r\n", 4) == 0) return true;
    }
    return false;
}

bool emergency_stream_connect(const char *host, const char *bearer_token) {
    if (!host || !*host || !bearer_token || !*bearer_token) return false;
    if (strstr(host, "://") || strchr(host, '/') || strchr(host, '#') || strchr(host, '\r') || strchr(host, '\n')) return false;
    if (strchr(bearer_token, '\r') || strchr(bearer_token, '\n')) return false;

    emergency_stream_disconnect();
    g_stream.setHandshakeTimeout(8);
    g_stream.setTimeout(10);
    g_stream.useBuiltinCACertBundle();
    if (!g_stream.connect(host, 443)) {
        Serial.println("[Emergency WSS] TLS connection failed.");
        return false;
    }

    // Generate Sec-WebSocket-Key: base64(random 16 bytes)
    uint8_t nonce[16];
    char client_key[32];
    esp_fill_random(nonce, sizeof(nonce));
    size_t key_len = b64_encode(nonce, sizeof(nonce), client_key, sizeof(client_key));
    if (key_len == 0) { emergency_stream_disconnect(); return false; }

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
    if (!wait_for_headers(headers, sizeof(headers)) || strncmp(headers, "HTTP/1.1 101", 12) != 0) {
        Serial.println("[Emergency WSS] Upgrade rejected or timed out.");
        emergency_stream_disconnect();
        return false;
    }

    char *accept = find_header_ci(headers, "Sec-WebSocket-Accept:");
    if (!accept) {
        Serial.println("[Emergency WSS] No Sec-WebSocket-Accept header.");
        emergency_stream_disconnect();
        return false;
    }
    accept += strlen("Sec-WebSocket-Accept:");
    while (*accept == ' ' || *accept == '\t') ++accept;
    char *end = strstr(accept, "\r\n");
    if (!end) { emergency_stream_disconnect(); return false; }
    *end = '\0';

    // Compute expected accept: base64(SHA1(client_key + WS GUID))
    char challenge[96];
    int chlen = snprintf(challenge, sizeof(challenge), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", client_key);
    if (chlen <= 0 || (size_t)chlen >= sizeof(challenge)) { emergency_stream_disconnect(); return false; }

    uint8_t digest[20];
    SHA1.begin();
    SHA1.write((const uint8_t *)challenge, (size_t)chlen);
    SHA1.result(digest);

    char expected[32];
    size_t exp_len = b64_encode(digest, sizeof(digest), expected, sizeof(expected));
    if (exp_len == 0) { emergency_stream_disconnect(); return false; }

    if (strcmp(accept, expected) != 0) {
        Serial.println("[Emergency WSS] Handshake verification failed.");
        emergency_stream_disconnect();
        return false;
    }

    g_rx_used = 0;
    g_last_ping_ms = millis();
    Serial.println("[Emergency WSS] Connected.");
    return true;
}

void emergency_stream_disconnect(void) {
    g_stream.stop();
    g_rx_used = 0;
}

bool emergency_stream_connected(void) { return g_stream.connected(); }

bool emergency_stream_send_json(const char *json) {
    if (!json) return false;
    size_t len = strlen(json);
    return send_frame(0x1, (const uint8_t *)json, len);
}

static void consume_rx(size_t count) {
    if (count >= g_rx_used) { g_rx_used = 0; return; }
    memmove(g_rx, g_rx + count, g_rx_used - count);
    g_rx_used -= count;
}

void emergency_stream_poll(emergency_stream_message_fn on_message) {
    if (!g_stream.connected()) return;
    int avail = g_stream.available();
    if (avail > 0) {
        size_t room = sizeof(g_rx) - g_rx_used;
        if (room == 0) { Serial.println("[Emergency WSS] Buffer overflow"); emergency_stream_disconnect(); return; }
        size_t cnt = (size_t)avail < room ? (size_t)avail : room;
        int r = g_stream.read(g_rx + g_rx_used, cnt);
        if (r > 0) g_rx_used += (size_t)r;
    }
    while (g_rx_used >= 2) {
        uint8_t first  = g_rx[0];
        uint8_t second = g_rx[1];
        uint8_t opcode = first & 0x0F;
        bool    masked = (second & 0x80) != 0;
        uint64_t len   = second & 0x7F;
        size_t offset  = 2;
        if ((first & 0x70) || !(first & 0x80)) { emergency_stream_disconnect(); return; }
        if      (len == 126) { if (g_rx_used < 4)  return; len = ((uint16_t)g_rx[2] << 8) | g_rx[3]; offset = 4; }
        else if (len == 127) { if (g_rx_used < 10) return; len = 0; for (int i=2;i<10;++i) len=(len<<8)|g_rx[i]; offset=10; }
        if (masked || len > sizeof(g_rx) - 14 || (opcode >= 0x8 && len > 125)) { emergency_stream_disconnect(); return; }
        if (g_rx_used < offset + (size_t)len) return;
        if (opcode == 0x1 && on_message) {
            // The callback receives the frame length, so do not NUL-terminate
            // in-place: offset+len is the next frame's header when TCP has
            // coalesced multiple WebSocket messages into this read buffer.
            on_message((const char *)(g_rx + offset), (size_t)len);
        } else if (opcode == 0x9) {
            if (!send_frame(0xA, g_rx + offset, (size_t)len)) { emergency_stream_disconnect(); return; }
        } else if (opcode == 0x8) { emergency_stream_disconnect(); return; }
        else if (opcode != 0xA) { emergency_stream_disconnect(); return; }
        consume_rx(offset + (size_t)len);
    }
    if (millis() - g_last_ping_ms >= 25000) {
        if (!send_frame(0x9, nullptr, 0)) emergency_stream_disconnect();
        g_last_ping_ms = millis();
    }
}
