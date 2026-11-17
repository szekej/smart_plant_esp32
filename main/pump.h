#ifndef PUMP_H
#define PUMP_H

#include <stdint.h>
#include "esp_err.h"

#define PUMP_MAX_RUNTIME_MS 5000

esp_err_t pump_init(void);
esp_err_t pump_start(uint32_t duration_ms);
esp_err_t pump_stop(void);

#endif