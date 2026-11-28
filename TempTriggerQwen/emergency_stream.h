#ifndef EMERGENCY_STREAM_H
#define EMERGENCY_STREAM_H

#include <stddef.h>

typedef void (*emergency_stream_message_fn)(const char *message, size_t length);

bool emergency_stream_connect(const char *host, const char *bearer_token);
void emergency_stream_disconnect(void);
bool emergency_stream_connected(void);
bool emergency_stream_send_json(const char *json);
void emergency_stream_poll(emergency_stream_message_fn on_message);

#endif  // EMERGENCY_STREAM_H
