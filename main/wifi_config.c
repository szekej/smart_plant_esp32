#include "wifi_secrets.h"
#include "wifi_config.h"

#include <string.h>

#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "WIFI_CONFIG";

#define WIFI_NVS_NAMESPACE "wifi_config"


esp_err_t wifi_config_load(wifi_credentials_t *config)
{
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(config, 0, sizeof(*config));

    strlcpy(config->router_ssid,
            ROUTER_WIFI_SSID,
            sizeof(config->router_ssid));

    strlcpy(config->router_password,
            ROUTER_WIFI_PASSWORD,
            sizeof(config->router_password));

    strlcpy(config->hotspot_ssid,
            HOTSPOT_WIFI_SSID,
            sizeof(config->hotspot_ssid));

    strlcpy(config->hotspot_password,
            HOTSPOT_WIFI_PASSWORD,
            sizeof(config->hotspot_password));

    ESP_LOGI(TAG, "Wi-Fi configuration loaded from secrets header");

    return ESP_OK;
}

esp_err_t wifi_config_save(const wifi_credentials_t *config)
{
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        WIFI_NVS_NAMESPACE,
        NVS_READWRITE,
        &handle
    );

    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_str(handle, "router_ssid",
                      config->router_ssid);

    if (err == ESP_OK) {
        err = nvs_set_str(handle, "router_pass",
                          config->router_password);
    }

    if (err == ESP_OK) {
        err = nvs_set_str(handle, "hotspot_ssid",
                          config->hotspot_ssid);
    }

    if (err == ESP_OK) {
        err = nvs_set_str(handle, "hotspot_pass",
                          config->hotspot_password);
    }

    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Wi-Fi configuration saved");
    }

    return err;
}
