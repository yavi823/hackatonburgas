#include "qwen_client.h"

#include <stdio.h>
#include <string.h>

#define REQUEST_CAP 2304
#define TRANSPORT_RESPONSE_CAP 6144

static void set_error(qwen_client_t *client, const char *message) {
    if (!client) return;
    snprintf(client->error, sizeof(client->error), "%s", message ? message : "Request failed");
}

static int copy_text(char *destination, size_t capacity, const char *source) {
    size_t n;
    if (!destination || !capacity || !source) return -1;
    n = strlen(source);
    if (n >= capacity) return -1;
    memcpy(destination, source, n + 1);
    return 0;
}

static int append_char(char *out, size_t cap, size_t *used, char value) {
    if (*used + 1 >= cap) return -1;
    out[(*used)++] = value;
    out[*used] = '\0';
    return 0;
}

static int append_json_string(char *out, size_t cap, size_t *used, const char *value) {
    const unsigned char *p = (const unsigned char *)value;
    if (append_char(out, cap, used, '"') != 0) return -1;
    while (*p) {
        unsigned char c = *p++;
        if (c == '"' || c == '\\') {
            if (append_char(out, cap, used, '\\') || append_char(out, cap, used, (char)c)) return -1;
        } else if (c < 0x20) {
            char escaped[7];
            int n = snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            if (n != 6 || *used + 6 >= cap) return -1;
            memcpy(out + *used, escaped, 6);
            *used += 6;
            out[*used] = '\0';
        } else if (append_char(out, cap, used, (char)c)) {
            return -1;
        }
    }
    return append_char(out, cap, used, '"');
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int read_hex4(const char **input, unsigned int *value) {
    unsigned int result = 0;
    int i, digit;
    for (i = 0; i < 4; ++i) {
        digit = hex_value((*input)[i]);
        if (digit < 0) return -1;
        result = (result << 4) | (unsigned int)digit;
    }
    *input += 4;
    *value = result;
    return 0;
}

static int append_utf8(char *out, size_t cap, size_t *used, unsigned int cp) {
    if (cp <= 0x7f) return append_char(out, cap, used, (char)cp);
    if (cp <= 0x7ff) {
        return append_char(out, cap, used, (char)(0xc0 | (cp >> 6))) ||
               append_char(out, cap, used, (char)(0x80 | (cp & 0x3f))) ? -1 : 0;
    }
    if (cp <= 0xffff) {
        return append_char(out, cap, used, (char)(0xe0 | (cp >> 12))) ||
               append_char(out, cap, used, (char)(0x80 | ((cp >> 6) & 0x3f))) ||
               append_char(out, cap, used, (char)(0x80 | (cp & 0x3f))) ? -1 : 0;
    }
    return append_char(out, cap, used, (char)(0xf0 | (cp >> 18))) ||
           append_char(out, cap, used, (char)(0x80 | ((cp >> 12) & 0x3f))) ||
           append_char(out, cap, used, (char)(0x80 | ((cp >> 6) & 0x3f))) ||
           append_char(out, cap, used, (char)(0x80 | (cp & 0x3f))) ? -1 : 0;
}

/* Decode the JSON string at *input, advancing input past its closing quote. */
static int read_json_string(const char **input, char *out, size_t cap) {
    size_t used = 0;
    const char *p = *input;
    if (*p++ != '"' || !cap) return -1;
    out[0] = '\0';
    while (*p && *p != '"') {
        unsigned int cp;
        char c = *p++;
        if (c == '\\') {
            c = *p++;
            if (!c) return -1;
            switch (c) {
                case '"': case '\\': case '/': if (append_char(out, cap, &used, c)) return -1; break;
                case 'b': if (append_char(out, cap, &used, '\b')) return -1; break;
                case 'f': if (append_char(out, cap, &used, '\f')) return -1; break;
                case 'n': if (append_char(out, cap, &used, '\n')) return -1; break;
                case 'r': if (append_char(out, cap, &used, '\r')) return -1; break;
                case 't': if (append_char(out, cap, &used, '\t')) return -1; break;
                case 'u':
                    if (read_hex4(&p, &cp)) return -1;
                    if (cp >= 0xd800 && cp <= 0xdbff && p[0] == '\\' && p[1] == 'u') {
                        unsigned int low;
                        p += 2;
                        if (read_hex4(&p, &low) || low < 0xdc00 || low > 0xdfff) return -1;
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    }
                    if (append_utf8(out, cap, &used, cp)) return -1;
                    break;
                default: return -1;
            }
        } else {
            if ((unsigned char)c < 0x20 || append_char(out, cap, &used, c)) return -1;
        }
    }
    if (*p != '"') return -1;
    *input = p + 1;
    return 0;
}

static int json_field(const char *json, const char *name, char *out, size_t cap) {
    char key[40];
    const char *p;
    size_t used = 0;
    if (append_json_string(key, sizeof(key), &used, name)) return -1;
    p = strstr(json, key);
    if (!p) return -1;
    p += used;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    if (*p++ != ':') return -1;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    return read_json_string(&p, out, cap);
}

static int request(qwen_client_t *client, const char *path, const char *body,
                   char *response, size_t response_cap) {
    size_t response_len = 0;
    int transport_result;
    if (!client || !client->post) return -1;
    client->last_status = 0;
    client->error[0] = '\0';
    response[0] = '\0';
    transport_result = client->post(client->transport_context, client->host, path,
                                    client->token, body, strlen(body),
                                    &client->last_status, response, response_cap,
                                    &response_len);
    if (transport_result != 0) {
        set_error(client, "HTTPS request failed; see Serial Monitor for [Qwen HTTPS] details");
        return -1;
    }
    if (response_len >= response_cap) {
        set_error(client, "Response buffer was too small");
        return -1;
    }
    response[response_len] = '\0';
    if (client->last_status < 200 || client->last_status >= 300) {
        if (json_field(response, "error", client->error, sizeof(client->error)) != 0)
            set_error(client, "Server returned an HTTP error");
        return -1;
    }
    return 0;
}

int qwen_client_setup(qwen_client_t *client, const char *host, const char *token,
                      qwen_https_post_fn post, void *transport_context) {
    if (!client || !host || !token || !post ||
        copy_text(client->host, sizeof(client->host), host) ||
        copy_text(client->token, sizeof(client->token), token)) return -1;
    client->post = post;
    client->transport_context = transport_context;
    client->max_tokens = QWEN_DEFAULT_MAX_TOKENS;
    client->last_status = 0;
    client->error[0] = '\0';
    return 0;
}

void qwen_client_set_max_tokens(qwen_client_t *client, unsigned int max_tokens) {
    if (!client) return;
    if (max_tokens < 32) max_tokens = 32;
    if (max_tokens > 512) max_tokens = 512;
    client->max_tokens = max_tokens;
}

int qwen_chat_create(qwen_client_t *client, char *chat_id_out, size_t capacity) {
    char response[1024];
    if (!chat_id_out || !capacity) return -1;
    if (request(client, "/api/chat/new", "{}", response, sizeof(response))) return -1;
    if (json_field(response, "chat_id", chat_id_out, capacity)) {
        set_error(client, "Server response did not contain a chat ID");
        return -1;
    }
    return 0;
}

int qwen_chat_send(qwen_client_t *client, const char *chat_id, const char *prompt,
                   char *response_out, size_t capacity) {
    /* Reusable static buffers keep this operation off the ESP32 task stack. */
    static char body[REQUEST_CAP];
    static char response[TRANSPORT_RESPONSE_CAP];
    size_t used = 0;
    char token_field[32];
    int n;
    if (!client || !chat_id || !prompt || !response_out || !capacity) return -1;
    body[0] = '\0';
    if (append_char(body, sizeof(body), &used, '{') ||
        append_json_string(body, sizeof(body), &used, "chat_id") ||
        append_char(body, sizeof(body), &used, ':') ||
        append_json_string(body, sizeof(body), &used, chat_id) ||
        append_char(body, sizeof(body), &used, ',') ||
        append_json_string(body, sizeof(body), &used, "prompt") ||
        append_char(body, sizeof(body), &used, ':') ||
        append_json_string(body, sizeof(body), &used, prompt) ||
        append_char(body, sizeof(body), &used, ',') ||
        append_json_string(body, sizeof(body), &used, "max_tokens") ||
        append_char(body, sizeof(body), &used, ':')) {
        set_error(client, "Prompt is too long for the fixed request buffer");
        return -1;
    }
    n = snprintf(token_field, sizeof(token_field), "%u", client->max_tokens);
    if (n <= 0 || (size_t)n >= sizeof(token_field) || used + (size_t)n + 2 >= sizeof(body)) {
        set_error(client, "Request buffer is too small");
        return -1;
    }
    memcpy(body + used, token_field, (size_t)n);
    used += (size_t)n;
    body[used++] = '}';
    body[used] = '\0';
    response_out[0] = '\0';
    if (request(client, "/api/chat", body, response, sizeof(response))) return -1;
    if (json_field(response, "response", response_out, capacity)) {
        set_error(client, "Reply did not fit the output buffer or was invalid JSON");
        return -1;
    }
    return 0;
}

int qwen_chat_reset(qwen_client_t *client, const char *chat_id) {
    char body[160];
    char response[128];
    size_t used = 0;
    if (!client || !chat_id) return -1;
    body[0] = '\0';
    if (append_char(body, sizeof(body), &used, '{') ||
        append_json_string(body, sizeof(body), &used, "chat_id") ||
        append_char(body, sizeof(body), &used, ':') ||
        append_json_string(body, sizeof(body), &used, chat_id) ||
        append_char(body, sizeof(body), &used, '}')) {
        set_error(client, "Chat ID is too long");
        return -1;
    }
    return request(client, "/api/reset", body, response, sizeof(response));
}

int qwen_emergency_post_json(qwen_client_t *client, const char *path,
                             const char *json_body, char *response_out,
                             size_t response_capacity) {
    size_t response_len = 0;
    int transport_result;
    if (!client || !path || !json_body || !response_out || response_capacity < 2 ||
        strncmp(path, "/api/emergency/", 15) != 0) {
        if (client) set_error(client, "Emergency path must start with /api/emergency/");
        return -1;
    }
    client->last_status = 0;
    client->error[0] = '\0';
    response_out[0] = '\0';
    transport_result = client->post(client->transport_context, client->host, path,
                                    client->token, json_body, strlen(json_body),
                                    &client->last_status, response_out,
                                    response_capacity, &response_len);
    if (transport_result != 0) {
        set_error(client, "HTTPS request failed; see Serial Monitor for [Qwen HTTPS] details");
        return -1;
    }
    if (response_len >= response_capacity) {
        set_error(client, "Response buffer was too small");
        return -1;
    }
    response_out[response_len] = '\0';
    if (client->last_status < 200 || client->last_status >= 300) {
        if (json_field(response_out, "error", client->error, sizeof(client->error)) != 0)
            set_error(client, "Server returned an HTTP error");
        return -1;
    }
    return 0;
}

int qwen_client_last_status(const qwen_client_t *client) {
    return client ? client->last_status : 0;
}

const char *qwen_client_error(const qwen_client_t *client) {
    return client ? client->error : "Invalid client";
}
