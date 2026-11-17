#ifndef WATERING_H
#define WATERING_H

#include <stdbool.h>
#include "esp_err.h"

// Konfiguracja automatycznego podlewania.
typedef struct {
    bool enabled;
    bool dry_run;
    int start_threshold;
    int stop_threshold;
} watering_config_t;

// Aktualny etap automatycznego podlewania.
typedef enum {
    WATERING_STATE_IDLE,
    WATERING_STATE_WATERING,
    WATERING_STATE_SOAKING,
    WATERING_STATE_COOLDOWN
} watering_state_t;

// Status przekazywany do dashboardu.
typedef struct {
    watering_state_t state;
    int remaining_seconds;
    bool enabled;
    bool dry_run;
} watering_status_t;

esp_err_t watering_init(void);

void watering_process(int moisture);

void watering_get_config(watering_config_t *config);

esp_err_t watering_set_config(
    bool enabled,
    int start_threshold,
    int stop_threshold
);

void watering_get_status(watering_status_t *status);

#endif