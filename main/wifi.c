#include "wifi.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "nvs_flash.h"

static const char *TAG = "WIFI";

#define WIFI_SSID       "SmartPlant"
#define WIFI_PASSWORD   "SmartPlant123"
#define WIFI_CHANNEL    1
#define WIFI_MAX_CLIENTS 4

esp_err_t wifi_init(void)
{
    // Inicjalizacja pamięci NVS
    esp_err_t err = nvs_flash_init();

    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {

        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS initialization failed");
        return err;
    }

    // Inicjalizacja stosu sieciowego
    err = esp_netif_init();

    if (err != ESP_OK) {
        return err;
    }

    // Domyślna pętla zdarzeń
    err = esp_event_loop_create_default();

    if (err != ESP_OK) {
        return err;
    }

    // Interfejs Wi-Fi Access Point
    if (esp_netif_create_default_wifi_ap() == NULL) {
        return ESP_FAIL;
    }

    // Inicjalizacja sterownika Wi-Fi
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();

    err = esp_wifi_init(&config);

    if (err != ESP_OK) {
        return err;
    }

    // Konfiguracja sieci Access Point
    wifi_config_t wifi_config = {
        .ap = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASSWORD,
            .ssid_len = 0,
            .channel = WIFI_CHANNEL,
            .max_connection = WIFI_MAX_CLIENTS,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = {
                .required = false
            }
        }
    };

    // Ustawienie trybu Access Point
    err = esp_wifi_set_mode(WIFI_MODE_AP);

    if (err != ESP_OK) {
        return err;
    }

    // Zastosowanie konfiguracji sieci
    err = esp_wifi_set_config(WIFI_IF_AP, &wifi_config);

    if (err != ESP_OK) {
        return err;
    }

    // Uruchomienie Wi-Fi
    err = esp_wifi_start();

    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGI(TAG, "Wi-Fi Access Point started");
    ESP_LOGI(TAG, "SSID: %s", WIFI_SSID);
    ESP_LOGI(TAG, "IP: 192.168.4.1");

    return ESP_OK;
}