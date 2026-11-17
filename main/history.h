#ifndef HISTORY_H
#define HISTORY_H

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define HISTORY_CAPACITY 60

esp_err_t history_init(void);
esp_err_t history_clear(void);

void history_add(int percentage);

void history_persist_if_due(int percentage);

size_t history_get(
    int *values,
    int64_t *timestamps,
    size_t max_count
);

size_t history_get_persistent(
    int *values,
    int64_t *timestamps,
    size_t max_count
);

#endif