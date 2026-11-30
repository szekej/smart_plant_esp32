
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
#include "freertos/event_groups.h"
#include "freertos/task.h"


static const char *TAG = "WIFI";


/* ==========================================
 * Konfiguracja Access Point
 * ========================================== */

#define WIFI_SSID           "SmartPlant"
#define WIFI_PASSWORD       "SmartPlant123"
#define WIFI_CHANNEL        1
#define WIFI_MAX_CLIENTS    4


/* ==========================================
 * Zdarzenia Wi-Fi
 * ========================================== */

#define WIFI_CONNECTED_BIT       BIT0
#define WIFI_DISCONNECTED_BIT    BIT1

static EventGroupHandle_t s_wifi_event_group = NULL;

static wifi_credentials_t s_credentials;


/* ==========================================
 * Powiadomienia Telegram
 * ========================================== */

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


/* ==========================================
 * Deklaracje funkcji
 * ========================================== */

static esp_err_t wifi_connect_to_network(bool use_hotspot);


/* ==========================================
 * Handler zdarzeń Wi-Fi
 * ========================================== */

static void wifi_event_handler(
    void *arg,
    esp_event_base_t event_base,
    int32_t event_id,
    void *event_data
)
{
    if (event_base == WIFI_EVENT) {

        switch (event_id) {

            case WIFI_EVENT_STA_CONNECTED:

                ESP_LOGI(TAG, "Station connected to access point");

                /*
                 * Samo STA_CONNECTED nie oznacza jeszcze,
                 * że urządzenie uzyskało adres IP.
                 */
                break;


            case WIFI_EVENT_STA_DISCONNECTED: {

                wifi_event_sta_disconnected_t *event =
                    (wifi_event_sta_disconnected_t *)event_data;

                ESP_LOGW(
                    TAG,
                    "Wi-Fi disconnected. Reason: %d",
                    event->reason
                );

                if (s_wifi_event_group != NULL) {

                    xEventGroupClearBits(
                        s_wifi_event_group,
                        WIFI_CONNECTED_BIT
                    );

                    xEventGroupSetBits(
                        s_wifi_event_group,
                        WIFI_DISCONNECTED_BIT
                    );
                }

                break;
            }

            default:
                break;
        }
    }

    else if (
        event_base == IP_EVENT &&
        event_id == IP_EVENT_STA_GOT_IP
    ) {

        ip_event_got_ip_t *event =
            (ip_event_got_ip_t *)event_data;

        ESP_LOGI(
            TAG,
            "Station obtained IP: " IPSTR,
            IP2STR(&event->ip_info.ip)
        );

        if (s_wifi_event_group != NULL) {

            xEventGroupClearBits(
                s_wifi_event_group,
                WIFI_DISCONNECTED_BIT
            );

            xEventGroupSetBits(
                s_wifi_event_group,
                WIFI_CONNECTED_BIT
            );
        }
    }
}


/* ==========================================
 * Konfiguracja i połączenie STA
 * ========================================== */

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

        ESP_LOGW(
            TAG,
            "Selected Wi-Fi network is not configured"
        );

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

        ESP_LOGE(
            TAG,
            "Failed to configure Station: %s",
            esp_err_to_name(err)
        );

        return err;
    }

    ESP_LOGI(
        TAG,
        "Connecting to %s",
        use_hotspot ? "phone hotspot" : "router"
    );

    return esp_wifi_connect();
}


/* ==========================================
 * Oczekiwanie na uzyskanie adresu IP
 * ========================================== */

static bool wifi_wait_for_connection(uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();

    TickType_t timeout = pdMS_TO_TICKS(timeout_ms);

    while (true) {

        TickType_t elapsed = xTaskGetTickCount() - start;

        if (elapsed >= timeout) {
            ESP_LOGW(TAG, "Wi-Fi connection timeout");
            return false;
        }

        TickType_t remaining = timeout - elapsed;

        EventBits_t bits = xEventGroupWaitBits(
            s_wifi_event_group,
            WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT,
            pdTRUE,
            pdFALSE,
            remaining
        );

        if (bits & WIFI_CONNECTED_BIT) {

            /*
             * Dodatkowe sprawdzenie, czy STA faktycznie
             * ma aktywne połączenie z access pointem.
             */
            wifi_ap_record_t ap_info;

            if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
                return true;
            }

            ESP_LOGW(
                TAG,
                "Connection event received but AP is unavailable"
            );
        }

        /*
         * WIFI_DISCONNECTED_BIT nie kończy próby.
         * Nadal czekamy na GOT_IP aż do upływu timeoutu.
         */
        if (bits & WIFI_DISCONNECTED_BIT) {

            ESP_LOGW(
                TAG,
                "Station disconnected during connection attempt. Waiting for retry"
            );
        }

        if (bits == 0) {
            ESP_LOGW(TAG, "No Wi-Fi event before timeout");
            return false;
        }
    }
}


/* ==========================================
 * Oczekiwanie na rozłączenie
 * ========================================== */

static bool wifi_wait_for_disconnect(uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_DISCONNECTED_BIT,
        pdTRUE,
        pdTRUE,
        timeout_ms == portMAX_DELAY
            ? portMAX_DELAY
            : pdMS_TO_TICKS(timeout_ms)
    );

    return (bits & WIFI_DISCONNECTED_BIT) != 0;
}


/* ==========================================
 * Rozłączanie STA
 * ========================================== */

static bool wifi_disconnect_from_network(void)
{
    wifi_ap_record_t ap_info;

    esp_err_t ap_err = esp_wifi_sta_get_ap_info(&ap_info);

    /*
     * Wywołujemy disconnect również wtedy, gdy nie ma
     * aktywnego połączenia. Pozwala to przerwać trwającą
     * próbę łączenia przed skonfigurowaniem innej sieci.
     */
    xEventGroupClearBits(
        s_wifi_event_group,
        WIFI_DISCONNECTED_BIT
    );

    esp_err_t err = esp_wifi_disconnect();

    if (err == ESP_ERR_WIFI_NOT_CONNECT) {

        ESP_LOGI(
            TAG,
            "Station is already disconnected"
        );

        return true;
    }

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "Failed to disconnect: %s",
            esp_err_to_name(err)
        );

        return false;
    }

    if (ap_err == ESP_OK) {

        if (!wifi_wait_for_disconnect(5000)) {

            /*
            * Czekamy na zakończenie rozłączania również wtedy,
            * gdy STA nie uzyskało jeszcze połączenia.
            */
            if (!wifi_wait_for_disconnect(5000)) {

                wifi_ap_record_t current_ap;

                if (esp_wifi_sta_get_ap_info(&current_ap) == ESP_OK) {

                    ESP_LOGW(TAG, "Disconnect event timeout");

                    return false;
                }
            }

        }
    }

    ESP_LOGI(TAG, "Station disconnected");

    return true;
}


/* ==========================================
 * Zadanie ponownego łączenia Wi-Fi
 * ========================================== */

static void wifi_reconnect_task(void *pvParameters)
{
    const uint32_t connection_timeout = 15000;
    const uint32_t retry_interval = 30000;
    const uint32_t router_check_interval = 60000;

    bool router_configured =
        s_credentials.router_ssid[0] != '\0';

    bool hotspot_configured =
        s_credentials.hotspot_ssid[0] != '\0';

    /*
     * Router jest siecią podstawową.
     * Jeżeli nie został skonfigurowany,
     * zaczynamy od hotspotu.
     */
    bool use_hotspot = !router_configured;

    bool has_connected_once = false;
    bool connection_interrupted = false;

    while (true) {

        /*
         * Upewniamy się, że poprzednia próba
         * połączenia została zakończona.
         */
        if (!wifi_disconnect_from_network()) {

            ESP_LOGW(
                TAG,
                "Station is not ready for a new connection attempt"
            );

            vTaskDelay(pdMS_TO_TICKS(retry_interval));

            continue;
        }

        xEventGroupClearBits(
            s_wifi_event_group,
            WIFI_CONNECTED_BIT | WIFI_DISCONNECTED_BIT
        );

        ESP_LOGI(
            TAG,
            "Starting connection attempt using %s",
            use_hotspot ? "hotspot" : "router"
        );

        esp_err_t err = wifi_connect_to_network(use_hotspot);

        bool connected = false;

        if (err == ESP_OK) {

            connected = wifi_wait_for_connection(
                connection_timeout
            );

        } else {

            ESP_LOGW(
                TAG,
                "Connection request failed: %s",
                esp_err_to_name(err)
            );
        }


        /* ==================================
         * Połączenie udane
         * ================================== */

        if (connected) {

            ESP_LOGI(
                TAG,
                "Successfully connected using %s",
                use_hotspot ? "hotspot" : "router"
            );

            if (connection_interrupted) {

                wifi_notify(
                    "Smart Plant: Wi-Fi connection restored."
                );

                connection_interrupted = false;

            } else if (!has_connected_once) {

                wifi_notify(
                    "Smart Plant: Wi-Fi connected successfully."
                );
            }

            has_connected_once = true;


            /*
             * Jeżeli korzystamy z hotspotu,
             * okresowo sprawdzamy dostępność routera.
             */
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

                    wifi_notify(
                        "Smart Plant: Wi-Fi connection lost."
                    );

                    vTaskDelay(
                        pdMS_TO_TICKS(retry_interval)
                    );

                    use_hotspot = true;

                    continue;
                }

                ESP_LOGI(
                    TAG,
                    "Time to check router availability"
                );

                if (!wifi_disconnect_from_network()) {

                    ESP_LOGW(
                        TAG,
                        "Could not disconnect from hotspot"
                    );

                    vTaskDelay(
                        pdMS_TO_TICKS(retry_interval)
                    );

                    continue;
                }

                use_hotspot = false;

                continue;
            }


            /*
             * Router jest aktywny.
             * Czekamy na jego rozłączenie.
             */
            ESP_LOGI(
                TAG,
                "Waiting for network disconnection"
            );

            wifi_wait_for_disconnect(portMAX_DELAY);

            ESP_LOGW(TAG, "Network disconnected");

            connection_interrupted = true;

            wifi_notify(
                "Smart Plant: Wi-Fi connection lost."
            );

            /*
             * Przełączenie na sieć alternatywną.
             */
            if (!use_hotspot && hotspot_configured) {

                ESP_LOGW(
                    TAG,
                    "Router unavailable. Switching to hotspot"
                );

                use_hotspot = true;

            } else if (use_hotspot && router_configured) {

                ESP_LOGW(
                    TAG,
                    "Hotspot unavailable. Returning to router"
                );

                use_hotspot = false;

            } else {

                ESP_LOGW(
                    TAG,
                    "Retrying %s connection in 30 seconds",
                    use_hotspot ? "hotspot" : "router"
                );
            }

            vTaskDelay(
                pdMS_TO_TICKS(retry_interval)
            );

            continue;
        }


        /* ==================================
         * Połączenie nieudane
         * ================================== */

        ESP_LOGW(
            TAG,
            "Connection timeout or disconnection"
        );

        /*
         * Przerywamy poprzednią próbę połączenia,
         * zanim zaczniemy konfigurować kolejną sieć.
         */
        if (!wifi_disconnect_from_network()) {

            ESP_LOGW(
                TAG,
                "Could not confirm disconnection"
            );

            vTaskDelay(
                pdMS_TO_TICKS(retry_interval)
            );

            continue;
        }

        if (!use_hotspot && hotspot_configured) {

            ESP_LOGW(
                TAG,
                "Router unavailable. Switching to hotspot"
            );

            use_hotspot = true;

        } else if (use_hotspot && router_configured) {

            ESP_LOGW(
                TAG,
                "Hotspot unavailable. Switching to router"
            );

            use_hotspot = false;

        } else {

            ESP_LOGW(
                TAG,
                "Retrying %s connection in 30 seconds",
                use_hotspot ? "hotspot" : "router"
            );
        }

        vTaskDelay(
            pdMS_TO_TICKS(retry_interval)
        );
    }
}


/* ==========================================
 * Inicjalizacja Wi-Fi
 * ========================================== */

esp_err_t wifi_init(void)
{
    esp_err_t err;


    /* Event Group */

    s_wifi_event_group = xEventGroupCreate();

    if (s_wifi_event_group == NULL) {

        ESP_LOGE(
            TAG,
            "Failed to create Wi-Fi event group"
        );

        return ESP_ERR_NO_MEM;
    }


    /* Inicjalizacja stosu sieciowego */

    err = esp_netif_init();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize network interface");
        return err;
    }


    /* Domyślna pętla zdarzeń */

    err = esp_event_loop_create_default();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create default event loop");
        return err;
    }


    /* Rejestracja zdarzeń Wi-Fi */

    err = esp_event_handler_register(
        WIFI_EVENT,
        ESP_EVENT_ANY_ID,
        &wifi_event_handler,
        NULL
    );

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register Wi-Fi event handler");
        return err;
    }


    /* Rejestracja zdarzenia uzyskania IP */

    err = esp_event_handler_register(
        IP_EVENT,
        IP_EVENT_STA_GOT_IP,
        &wifi_event_handler,
        NULL
    );

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to register IP event handler");
        return err;
    }


    /* Interfejs Access Point */

    if (esp_netif_create_default_wifi_ap() == NULL) {

        ESP_LOGE(TAG, "Failed to create AP interface");

        return ESP_FAIL;
    }


    /* Interfejs Station */

    if (esp_netif_create_default_wifi_sta() == NULL) {

        ESP_LOGE(TAG, "Failed to create STA interface");

        return ESP_FAIL;
    }


    /* Inicjalizacja sterownika Wi-Fi */

    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();

    err = esp_wifi_init(&config);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize Wi-Fi driver");
        return err;
    }


    /* Wczytanie konfiguracji Wi-Fi */

    err = wifi_config_load(&s_credentials);

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "Failed to load Wi-Fi configuration"
        );

        return err;
    }


    /* Konfiguracja Access Point */

    wifi_config_t ap_config = {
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


    /* Tryb AP + STA */

    err = esp_wifi_set_mode(WIFI_MODE_APSTA);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set APSTA mode");
        return err;
    }


    /* Zastosowanie konfiguracji AP */

    err = esp_wifi_set_config(
        WIFI_IF_AP,
        &ap_config
    );

    if (err != ESP_OK) {

        ESP_LOGE(
            TAG,
            "Failed to configure Access Point"
        );

        return err;
    }


    /* Uruchomienie Wi-Fi */

    err = esp_wifi_start();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start Wi-Fi");
        return err;
    }


    /* Informacje diagnostyczne */

    ESP_LOGI(TAG, "Wi-Fi Access Point started");
    ESP_LOGI(TAG, "SSID: %s", WIFI_SSID);
    ESP_LOGI(TAG, "IP: 192.168.4.1");

    if (
        s_credentials.router_ssid[0] == '\0' &&
        s_credentials.hotspot_ssid[0] == '\0'
    ) {

        ESP_LOGW(
            TAG,
            "No external Wi-Fi networks configured"
        );

    }


    /* Zadanie ponownego łączenia */

    BaseType_t task_result = xTaskCreate(
        wifi_reconnect_task,
        "wifi_reconnect",
        4096,
        NULL,
        5,
        NULL
    );

    if (task_result != pdPASS) {

        ESP_LOGE(
            TAG,
            "Failed to create Wi-Fi reconnect task"
        );

        return ESP_FAIL;
    }

    return ESP_OK;
}
