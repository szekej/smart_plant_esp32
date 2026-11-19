
#ifndef WIFI_CONFIG_H
#define WIFI_CONFIG_H

#include "esp_err.h"

#define WIFI_SSID_MAX_LEN 32
#define WIFI_PASSWORD_MAX_LEN 64

typedef struct {
    char router_ssid[WIFI_SSID_MAX_LEN + 1];
    char router_password[WIFI_PASSWORD_MAX_LEN + 1];

    char hotspot_ssid[WIFI_SSID_MAX_LEN + 1];
    char hotspot_password[WIFI_PASSWORD_MAX_LEN + 1];
} wifi_credentials_t;

/**
 * Odczytuje konfigurację Wi-Fi z NVS.
 * Brak zapisanych danych nie jest błędem.
 */
esp_err_t wifi_config_load(wifi_credentials_t *config);

/**
 * Zapisuje konfigurację Wi-Fi w NVS.
 */
esp_err_t wifi_config_save(const wifi_credentials_t *config);

#endif
