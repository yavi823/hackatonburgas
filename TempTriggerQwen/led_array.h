#ifndef LED_ARRAY_H
#define LED_ARRAY_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
  LED_GREEN = 0,
  LED_YELLOW,
  LED_RED,
  LED_BLUE,
  LED_COUNT
} led_id_t;

typedef struct {
  uint8_t pin;
  const char *name;
} led_descriptor_t;

/* Configures all LED GPIO pins as outputs and initializes them OFF. */
void led_array_init(const led_descriptor_t *descriptors, size_t count, bool active_high);

/* Sets a single LED on or off. */
void led_array_set(led_id_t id, bool on);

/* Sets all LEDs to the same state. */
void led_array_set_all(bool on);

/* Returns the current logical state of an LED. */
bool led_array_get(led_id_t id);

/* Prints the current state of every LED to Serial. */
void led_array_print_status(void);

#endif  // LED_ARRAY_H
