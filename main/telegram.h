
#ifndef TELEGRAM_H
#define TELEGRAM_H

#include "esp_err.h"

/**
 * @brief Initializes the Telegram notification queue and worker task.
 */
esp_err_t telegram_init(void);

/**
 * @brief Adds a message to the Telegram notification queue.
 *
 * Does not wait for the HTTP request to finish.
 */
esp_err_t telegram_notify(const char *message);

#endif
