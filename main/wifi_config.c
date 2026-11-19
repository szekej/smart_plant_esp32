
#include "wifi_config.h"

#include <string.h>

#include "nvs.h"
#include "esp_log.h"

static const char *TAG = "WIFI_CONFIG";

#define WIFI_NVS_NAMESPACE "wifi_config"

static esp_err_t read_string(
    nvs_handle_t handle,
    const char *key,
    char *buffer,
    size_t buffer_size)
{
    size_t required_size = buffer_size;

    esp_err_t err = nvs_get_str(
        handle,
        key,
        buffer,
        &required_size
    );

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        buffer[0] = '\0';
        return ESP_OK;
    }

    return err;
}

esp_err_t wifi_config_load(wifi_credentials_t *config)
{
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(config, 0, sizeof(*config));

    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        WIFI_NVS_NAMESPACE,
        NVS_READONLY,
        &handle
    );

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "No saved Wi-Fi configuration");
        return ESP_OK;
    }

    if (err != ESP_OK) {
        return err;
    }

    err = read_string(
        handle, "router_ssid",
        config->router_ssid,
        sizeof(config->router_ssid)
    );

    if (err == ESP_OK) {
        err = read_string(
            handle, "router_pass",
            config->router_password,
            sizeof(config->router_password)
        );
    }

    if (err == ESP_OK) {
        err = read_string(
            handle, "hotspot_ssid",
            config->hotspot_ssid,
            sizeof(config->hotspot_ssid)
        );
    }

    if (err == ESP_OK) {
        err = read_string(
            handle, "hotspot_pass",
            config->hotspot_password,
            sizeof(config->hotspot_password)
        );
    }

    nvs_close(handle);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Wi-Fi configuration loaded");
    }

    return err;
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
