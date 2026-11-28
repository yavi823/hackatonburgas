#ifndef QWEN_ESP32_TRANSPORT_H
#define QWEN_ESP32_TRANSPORT_H

#include "qwen_client.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Call after Wi-Fi is connected. host is the tunnel DNS name, without https://. */
int qwen_esp32_setup(qwen_client_t *client, const char *host, const char *share_token);

#ifdef __cplusplus
}
#endif
#endif
