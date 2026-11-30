#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "telegram.h"

#include "wifi.h"
#include "wifi_config.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "WIFI";

static void wifi_notify(const char *message)
{
    esp_err_t err = telegram_notify(message);

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to enqueue Wi-Fi notification: %s",
            esp_err_to_name(err)
        );
    }
}

static void wifi_notify_recovery(void)
{
    wifi_notify("Smart Plant: Wi-Fi connection lost.");
    wifi_notify("Smart Plant: Wi-Fi connection restored.");
}

static wifi_credentials_t s_credentials;

typedef enum {
    WIFI_EVENT_CONNECTED,
    WIFI_EVENT_DISCONNECTED
} wifi_event_type_t;

static QueueHandle_t s_wifi_event_queue = NULL;


static esp_err_t wifi_connect_to_network(bool use_hotspot);

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data)
{
    if (event_base == WIFI_EVENT) {

        switch (event_id) {

            case WIFI_EVENT_STA_CONNECTED:
                ESP_LOGI(TAG, "Connected to Wi-Fi network");
                break;

            case WIFI_EVENT_STA_DISCONNECTED: {
                wifi_event_sta_disconnected_t *event =
                    (wifi_event_sta_disconnected_t *)event_data;

                ESP_LOGW(
                    TAG,
                    "Wi-Fi disconnected. Reason: %d",
                    event->reason
                );

                wifi_event_type_t event_type = WIFI_EVENT_DISCONNECTED;

                if (xQueueSend(
                        s_wifi_event_queue,
                        &event_type,
                        0
                    ) != pdTRUE) {

                    ESP_LOGE(TAG, "Failed to send Wi-Fi event to queue");
                }

                break;
            }
            default:
                break;
        }
    }

    else if (event_base == IP_EVENT &&
             event_id == IP_EVENT_STA_GOT_IP) {

        ip_event_got_ip_t *event =
            (ip_event_got_ip_t *)event_data;

        ESP_LOGI(
            TAG,
            "Station obtained IP: " IPSTR,
            IP2STR(&event->ip_info.ip)
        );

        wifi_event_type_t event_type = WIFI_EVENT_CONNECTED;

        if (xQueueSend(
                s_wifi_event_queue,
                &event_type,
                0
            ) != pdTRUE) {

            ESP_LOGE(TAG, "Failed to send Wi-Fi event to queue");
        }
    }
}

#define WIFI_SSID       "SmartPlant"
#define WIFI_PASSWORD   "SmartPlant123"
#define WIFI_CHANNEL    1
#define WIFI_MAX_CLIENTS 4

static esp_err_t wifi_connect_to_network(bool use_hotspot)
{
    const char *ssid;
    const char *password;

    if (use_hotspot) {
        ssid = s_credentials.hotspot_ssid;
        password = s_credentials.hotspot_password;
    } else {
        ssid = s_credentials.router_ssid;
        password = s_credentials.router_password;
    }

    if (ssid[0] == '\0') {
        ESP_LOGW(TAG, "Selected Wi-Fi network is not configured");
        return ESP_ERR_NOT_FOUND;
    }

    wifi_config_t sta_config = {0};

    strlcpy(
        (char *)sta_config.sta.ssid,
        ssid,
        sizeof(sta_config.sta.ssid)
    );

    strlcpy(
        (char *)sta_config.sta.password,
        password,
        sizeof(sta_config.sta.password)
    );

    sta_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    esp_err_t err = esp_wifi_set_config(
        WIFI_IF_STA,
        &sta_config
    );

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure Station");
        return err;
    }

    ESP_LOGI(
        TAG,
        "Connecting to %s",
        use_hotspot ? "phone hotspot" : "router"
    );

    return esp_wifi_connect();
}

static bool wifi_wait_for_connection(uint32_t timeout_ms)
{
    wifi_event_type_t event;

    if (xQueueReceive(
            s_wifi_event_queue,
            &event,
            pdMS_TO_TICKS(timeout_ms)
        ) == pdTRUE) {

        return event == WIFI_EVENT_CONNECTED;
    }

    return false;
}

static bool wifi_wait_for_disconnect(uint32_t timeout_ms)
{
    wifi_event_type_t event;

    TickType_t start = xTaskGetTickCount();
    TickType_t timeout = pdMS_TO_TICKS(timeout_ms);

    while (true) {

        TickType_t elapsed = xTaskGetTickCount() - start;

        if (timeout_ms != portMAX_DELAY && elapsed >= timeout) {
            return false;
        }

        TickType_t remaining = (timeout_ms == portMAX_DELAY)
            ? portMAX_DELAY
            : timeout - elapsed;

        if (xQueueReceive(
                s_wifi_event_queue,
                &event,
                remaining
            ) != pdTRUE) {

            return false;
        }

        if (event == WIFI_EVENT_DISCONNECTED) {
            return true;
        }
    }
}

static bool wifi_disconnect_from_network(void)
{
    // Sprawdzamy, czy STA jest faktycznie połączone.
    wifi_ap_record_t ap_info;

    esp_err_t err = esp_wifi_sta_get_ap_info(&ap_info);

    if (err != ESP_OK) {
        ESP_LOGI(TAG, "Station is already disconnected");
        return true;
    }

    // Rozłączamy tylko wtedy, gdy istnieje aktywne połączenie.
    err = esp_wifi_disconnect();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to disconnect: %s", esp_err_to_name(err));
        return false;
    }

    if (!wifi_wait_for_disconnect(5000)) {
        ESP_LOGW(TAG, "Disconnect event timeout");
        return false;
    }

    ESP_LOGI(TAG, "Station disconnected successfully");

    return true;
}

// ==========================================
// Zadanie ponownego łączenia Wi-Fi
// ==========================================

static void wifi_reconnect_task(void *pvParameters)
{
    const uint32_t connection_timeout = 15000;
    const uint32_t retry_interval = 30000;
    const uint32_t router_check_interval = 60000;

    bool router_configured = s_credentials.router_ssid[0] != '\0';
    bool hotspot_configured = s_credentials.hotspot_ssid[0] != '\0';

    bool use_hotspot = !router_configured;

    bool has_connected_once = false;
    bool connection_interrupted = false;

    while (true) {

        // Przed każdą próbą upewniamy się, że STA nie jest
        // połączone z poprzednią siecią.
        if (!wifi_disconnect_from_network()) {
            ESP_LOGW(TAG, "Station is not ready for a new connection attempt");

            vTaskDelay(pdMS_TO_TICKS(retry_interval));
            continue;
        }

        xQueueReset(s_wifi_event_queue);

        ESP_LOGI(
            TAG,
            "Starting connection attempt using %s",
            use_hotspot ? "hotspot" : "router"
        );

        esp_err_t err = wifi_connect_to_network(use_hotspot);

        bool connected = false;

        if (err == ESP_OK) {
            connected = wifi_wait_for_connection(connection_timeout);
        } else {
            ESP_LOGW(TAG, "Connection request failed: %s",
                     esp_err_to_name(err));
        }

        if (connected) {

            ESP_LOGI(
                TAG,
                "Successfully connected using %s",
                use_hotspot ? "hotspot" : "router"
            );

            if (connection_interrupted) {
                wifi_notify_recovery();
                connection_interrupted = false;
            } else if (!has_connected_once) {
                wifi_notify("Smart Plant: Wi-Fi connected successfully.");
            }

            has_connected_once = true;
            if (use_hotspot && router_configured) {

                ESP_LOGI(
                    TAG,
                    "Hotspot active. Router will be checked in 60 seconds"
                );

                bool disconnected = wifi_wait_for_disconnect(
                    router_check_interval
                );

                if (disconnected) {

                    ESP_LOGW(TAG, "Hotspot disconnected");
                    connection_interrupted = true;

                    vTaskDelay(pdMS_TO_TICKS(retry_interval));
                    use_hotspot = true;
                    continue;

                } else {

                    ESP_LOGI(TAG, "Time to check router availability");

                    if (!wifi_disconnect_from_network()) {
                        ESP_LOGW(TAG, "Could not disconnect from hotspot");

                        vTaskDelay(pdMS_TO_TICKS(retry_interval));
                        continue;
                    }

                    use_hotspot = false;
                    continue;
                }
            }

            ESP_LOGI(TAG, "Waiting for network disconnection");

            wifi_wait_for_disconnect(portMAX_DELAY);

            ESP_LOGW(TAG, "Network disconnected");
            connection_interrupted = true;

            if (!use_hotspot && hotspot_configured) {
                ESP_LOGW(TAG, "Router unavailable. Switching to hotspot");
                use_hotspot = true;
            } else if (use_hotspot && router_configured) {
                ESP_LOGW(TAG, "Hotspot unavailable. Returning to router");
                use_hotspot = false;
            } else {
                ESP_LOGW(TAG, "Retrying %s connection in 30 seconds",
                        use_hotspot ? "hotspot" : "router");
            }

            vTaskDelay(pdMS_TO_TICKS(retry_interval));
            continue;
        }

        ESP_LOGW(TAG, "Connection timeout or disconnection");

        // Upewniamy się, że poprzednia próba została zakończona.
        if (!wifi_disconnect_from_network()) {
            ESP_LOGW(TAG, "Could not confirm disconnection");

            vTaskDelay(pdMS_TO_TICKS(retry_interval));
            continue;
        }
        if (!use_hotspot && hotspot_configured) {
            ESP_LOGW(TAG, "Router unavailable. Switching to hotspot");
            use_hotspot = true;
        } else if (use_hotspot && router_configured) {
            ESP_LOGW(TAG, "Hotspot unavailable. Switching to router");
            use_hotspot = false;
        } else {
            ESP_LOGW(TAG, "Retrying %s connection in 30 seconds",
                    use_hotspot ? "hotspot" : "router");
        }

        vTaskDelay(pdMS_TO_TICKS(retry_interval));
    }
}


esp_err_t wifi_init(void)
{
    esp_err_t err;

    s_wifi_event_queue = xQueueCreate(10, sizeof(wifi_event_type_t));

    if (s_wifi_event_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create Wi-Fi event queue");
        return ESP_ERR_NO_MEM;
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

    // Rejestracja obsługi zdarzeń Wi-Fi
    err = esp_event_handler_register(
        WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        &wifi_event_handler,
        NULL
    );

    if (err != ESP_OK) {
        return err;
    }

    // Rejestracja zdarzenia otrzymania adresu IP
    err = esp_event_handler_register(
        IP_EVENT,
        IP_EVENT_STA_GOT_IP,
        &wifi_event_handler,
        NULL
    );

    if (err != ESP_OK) {
        return err;
    }

    // Interfejs Wi-Fi Access Point
    if (esp_netif_create_default_wifi_ap() == NULL) {
        return ESP_FAIL;
    }

    // Interfejs Wi-Fi Station
    if (esp_netif_create_default_wifi_sta() == NULL) {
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

    err = wifi_config_load(&s_credentials);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to load Wi-Fi configuration");
        return err;
    }

    // Ustawienie trybu Access Point
    err = esp_wifi_set_mode(WIFI_MODE_APSTA);

    if (err != ESP_OK) {
        return err;
    }

    // Zastosowanie konfiguracji sieci Access Point
    err = esp_wifi_set_config(WIFI_IF_AP, &wifi_config);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure Access Point");
        return err;
    }

    // Uruchomienie Wi-Fi
    err = esp_wifi_start();

    if (err != ESP_OK) {
        return err;
    }

    if (s_credentials.router_ssid[0] == '\0' &&
    s_credentials.hotspot_ssid[0] == '\0') {

    ESP_LOGW(TAG, "No external Wi-Fi networks configured");
}

    ESP_LOGI(TAG, "Wi-Fi Access Point started");
    ESP_LOGI(TAG, "SSID: %s", WIFI_SSID);
    ESP_LOGI(TAG, "IP: 192.168.4.1");

    BaseType_t task_result = xTaskCreate(
        wifi_reconnect_task,
        "wifi_reconnect",
        4096,
        NULL,
        5,
        NULL
    );

    if (task_result != pdPASS) {
        ESP_LOGE(TAG, "Failed to create Wi-Fi reconnect task");
        return ESP_FAIL;
    }

    return ESP_OK;
}