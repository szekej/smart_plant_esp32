
#include "wifi_config.h"
#include "wifi_secrets.h"

#include <string.h>

#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "WIFI_CONFIG";

#define WIFI_NVS_NAMESPACE "wifi_config"

/*
 * Nazwy kluczy NVS.
 *
 * Uwaga: nazwa klucza NVS może mieć maksymalnie
 * 15 znaków (bez terminującego znaku NULL).
 */
#define NVS_KEY_ROUTER_SSID       "router_ssid"
#define NVS_KEY_ROUTER_PASSWORD   "router_password"
#define NVS_KEY_HOTSPOT_SSID      "hotspot_ssid"
#define NVS_KEY_HOTSPOT_PASSWORD  "hotspot_pass"


/*
 * Wczytuje pojedynczą wartość z NVS.
 *
 * Jeżeli klucz nie istnieje, wystąpi błąd albo
 * wartość jest zbyt długa, pozostawia wartość
 * zapasową pobraną wcześniej z wifi_secrets.h.
 *
 * Pusty string zapisany w NVS jest traktowany
 * jako celowa konfiguracja pustej wartości.
 */
static void wifi_config_load_value(
    nvs_handle_t handle,
    const char *key,
    char *destination,
    size_t destination_size
)
{
    size_t required_size = 0;

    esp_err_t err = nvs_get_str(
        handle,
        key,
        NULL,
        &required_size
    );

    if (err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "NVS key '%s' unavailable: %s. Using fallback",
            key,
            esp_err_to_name(err)
        );
        return;
    }

    if (required_size == 0 || required_size > destination_size) {
        ESP_LOGW(
            TAG,
            "NVS value '%s' has invalid size. Using fallback",
            key
        );
        return;
    }

    char buffer[WIFI_PASSWORD_MAX_LEN + 1] = {0};

    if (required_size > sizeof(buffer)) {
        ESP_LOGW(
            TAG,
            "NVS value '%s' exceeds buffer size. Using fallback",
            key
        );
        return;
    }

    err = nvs_get_str(
        handle,
        key,
        buffer,
        &required_size
    );

    if (err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "Failed to read NVS key '%s': %s. Using fallback",
            key,
            esp_err_to_name(err)
        );
        return;
    }

    strlcpy(destination, buffer, destination_size);

    ESP_LOGI(TAG, "Loaded '%s' from NVS", key);
}


/*
 * Wczytuje konfigurację Wi-Fi.
 *
 * Priorytet:
 * 1. Dane zapisane przez dashboard w NVS.
 * 2. Dane zapasowe z wifi_secrets.h.
 *
 * Fallback jest wykonywany niezależnie dla każdego pola.
 */
esp_err_t wifi_config_load(wifi_credentials_t *config)
{
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(config, 0, sizeof(*config));

    /*
     * Najpierw konfiguracja zapasowa.
     */
    strlcpy(
        config->router_ssid,
        ROUTER_WIFI_SSID,
        sizeof(config->router_ssid)
    );

    strlcpy(
        config->router_password,
        ROUTER_WIFI_PASSWORD,
        sizeof(config->router_password)
    );

    strlcpy(
        config->hotspot_ssid,
        HOTSPOT_WIFI_SSID,
        sizeof(config->hotspot_ssid)
    );

    strlcpy(
        config->hotspot_password,
        HOTSPOT_WIFI_PASSWORD,
        sizeof(config->hotspot_password)
    );

    ESP_LOGI(TAG, "Fallback Wi-Fi configuration loaded");

    /*
     * Następnie próbujemy odczytać konfigurację NVS.
     */
    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        WIFI_NVS_NAMESPACE,
        NVS_READONLY,
        &handle
    );

    if (err != ESP_OK) {
        ESP_LOGW(
            TAG,
            "Cannot open Wi-Fi NVS namespace: %s. Using secrets header",
            esp_err_to_name(err)
        );

        return ESP_OK;
    }

    wifi_config_load_value(
        handle,
        NVS_KEY_ROUTER_SSID,
        config->router_ssid,
        sizeof(config->router_ssid)
    );

    wifi_config_load_value(
        handle,
        NVS_KEY_ROUTER_PASSWORD,
        config->router_password,
        sizeof(config->router_password)
    );

    wifi_config_load_value(
        handle,
        NVS_KEY_HOTSPOT_SSID,
        config->hotspot_ssid,
        sizeof(config->hotspot_ssid)
    );

    wifi_config_load_value(
        handle,
        NVS_KEY_HOTSPOT_PASSWORD,
        config->hotspot_password,
        sizeof(config->hotspot_password)
    );

    nvs_close(handle);

    ESP_LOGI(TAG, "Wi-Fi configuration loading completed");

    ESP_LOGI(
        TAG,
        "Router configured: %s",
        config->router_ssid[0] != '\0' ? "yes" : "no"
    );

    ESP_LOGI(
        TAG,
        "Hotspot configured: %s",
        config->hotspot_ssid[0] != '\0' ? "yes" : "no"
    );

    return ESP_OK;
}


/*
 * Zapisuje konfigurację Wi-Fi do NVS.
 *
 * Wywoływane przez dashboard poprzez
 * endpoint /api/wifi/config.
 */
esp_err_t wifi_config_save(const wifi_credentials_t *config)
{
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * Sprawdzenie, czy wszystkie pola zawierają
     * terminujący znak NULL.
     */
    if (
        memchr(config->router_ssid, '\0',
               sizeof(config->router_ssid)) == NULL ||
        memchr(config->router_password, '\0',
               sizeof(config->router_password)) == NULL ||
        memchr(config->hotspot_ssid, '\0',
               sizeof(config->hotspot_ssid)) == NULL ||
        memchr(config->hotspot_password, '\0',
               sizeof(config->hotspot_password)) == NULL
    ) {
        ESP_LOGE(TAG, "Invalid Wi-Fi configuration strings");
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        WIFI_NVS_NAMESPACE,
        NVS_READWRITE,
        &handle
    );

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to open NVS for writing: %s",
            esp_err_to_name(err)
        );
        return err;
    }

    err = nvs_set_str(
        handle,
        NVS_KEY_ROUTER_SSID,
        config->router_ssid
    );

    if (err == ESP_OK) {
        err = nvs_set_str(
            handle,
            NVS_KEY_ROUTER_PASSWORD,
            config->router_password
        );
    }

    if (err == ESP_OK) {
        err = nvs_set_str(
            handle,
            NVS_KEY_HOTSPOT_SSID,
            config->hotspot_ssid
        );
    }

    if (err == ESP_OK) {
        err = nvs_set_str(
            handle,
            NVS_KEY_HOTSPOT_PASSWORD,
            config->hotspot_password
        );
    }

    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to save Wi-Fi configuration: %s",
            esp_err_to_name(err)
        );
        return err;
    }

    ESP_LOGI(TAG, "Wi-Fi configuration saved to NVS");

    return ESP_OK;
}
