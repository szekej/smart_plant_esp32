
#ifndef TELEGRAM_H
#define TELEGRAM_H

#include "esp_err.h"

/**
 * @brief Initializes the Telegram notification module.
 *
 * @return ESP_OK if initialization was successful.
 */
esp_err_t telegram_init(void);

/**
 * @brief Sends a text message to the configured Telegram chat.
 *
 * @param message Message content.
 * @return ESP_OK if the message was sent successfully.
 */
esp_err_t telegram_send_message(const char *message);

#endif
