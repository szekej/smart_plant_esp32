#ifndef SENSOR_H
#define SENSOR_H

#include <stdint.h>
#include "esp_err.h"

esp_err_t sensor_init(void);
esp_err_t sensor_read_raw(int *raw_value);
esp_err_t sensor_read_percentage(int *percentage);

#endif