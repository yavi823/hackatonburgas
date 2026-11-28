#ifndef QWEN_CLIENT_H
#define QWEN_CLIENT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define QWEN_HOST_CAP 128
#define QWEN_TOKEN_CAP 64
#define QWEN_CHAT_ID_CAP 64
#define QWEN_DEFAULT_MAX_TOKENS 96

/* The platform supplies HTTPS. Keep the protocol core portable C and fixed-buffer. */
typedef int (*qwen_https_post_fn)(
    void *context,
    const char *host,
    const char *path,
    const char *bearer_token,
    const char *body,
    size_t body_length,
    int *http_status,
    char *response,
    size_t response_capacity,
    size_t *response_length);

typedef struct {
    char host[QWEN_HOST_CAP];
    char token[QWEN_TOKEN_CAP];
    qwen_https_post_fn post;
    void *transport_context;
    unsigned int max_tokens;
    int last_status;
    char error[96];
} qwen_client_t;

/* host is just the DNS name (no https://, path, or fragment). */
int qwen_client_setup(qwen_client_t *client, const char *host,
                      const char *token, qwen_https_post_fn post,
                      void *transport_context);
void qwen_client_set_max_tokens(qwen_client_t *client, unsigned int max_tokens);

/* Create an empty server-side conversation and return its ID in chat_id_out. */
int qwen_chat_create(qwen_client_t *client, char *chat_id_out, size_t capacity);

/* Send a prompt; response_out receives only the decoded assistant text. */
int qwen_chat_send(qwen_client_t *client, const char *chat_id,
                   const char *prompt, char *response_out, size_t capacity);

/* Clear the conversation while keeping its ID. */
int qwen_chat_reset(qwen_client_t *client, const char *chat_id);

/* POST caller-built JSON to an /api/emergency/ route and return raw JSON.
 * Use a separate client/token for guardian and fridge roles. */
int qwen_emergency_post_json(qwen_client_t *client, const char *path,
                             const char *json_body, char *response_out,
                             size_t response_capacity);

/* Last HTTP status (0 if no request was made) and human-readable error. */
int qwen_client_last_status(const qwen_client_t *client);
const char *qwen_client_error(const qwen_client_t *client);

#ifdef __cplusplus
}
#endif
#endif
