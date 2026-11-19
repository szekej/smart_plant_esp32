
#include <stdio.h>
#include <string.h>

#include "telegram.h"
#include "telegram_secrets.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

#include "cJSON.h"

static const char *TAG = "TELEGRAM";

#define TELEGRAM_RESPONSE_SIZE 512

typedef struct {
    char data[TELEGRAM_RESPONSE_SIZE];
    size_t length;
} telegram_response_t;


// Odbieranie odpowiedzi HTTP
static esp_err_t telegram_http_event_handler(
    esp_http_client_event_t *event)
{
    telegram_response_t *response =
        (telegram_response_t *)event->user_data;

    if (event->event_id == HTTP_EVENT_ON_DATA &&
        response != NULL &&
        event->data != NULL) {

        size_t available =
            sizeof(response->data) - response->length - 1;

        size_t copy_length =
            event->data_len < available
                ? event->data_len
                : available;

        memcpy(
            response->data + response->length,
            event->data,
            copy_length
        );

        response->length += copy_length;
        response->data[response->length] = '\0';
    }

    return ESP_OK;
}


// Inicjalizacja modułu Telegram
esp_err_t telegram_init(void)
{
    if (strlen(TELEGRAM_BOT_TOKEN) == 0 ||
        strcmp(TELEGRAM_BOT_TOKEN, "TWOJ_TOKEN") == 0 ||
        strlen(TELEGRAM_CHAT_ID) == 0) {

        ESP_LOGE(TAG, "Telegram credentials are not configured");
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Telegram module initialized");

    return ESP_OK;
}


// Wysyłanie wiadomości Telegram
esp_err_t telegram_send_message(const char *message)
{
    if (message == NULL || message[0] == '\0') {
        ESP_LOGE(TAG, "Message cannot be empty");
        return ESP_ERR_INVALID_ARG;
    }

    // Sprawdzenie połączenia Wi-Fi
    wifi_ap_record_t ap_info;

    if (esp_wifi_sta_get_ap_info(&ap_info) != ESP_OK) {
        ESP_LOGW(TAG, "No Wi-Fi connection. Message not sent");
        return ESP_ERR_INVALID_STATE;
    }

    // Przygotowanie JSON
    cJSON *json = cJSON_CreateObject();

    if (json == NULL) {
        return ESP_ERR_NO_MEM;
    }

    cJSON_AddStringToObject(
        json,
        "chat_id",
        TELEGRAM_CHAT_ID
    );

    cJSON_AddStringToObject(
        json,
        "text",
        message
    );

    char *post_data = cJSON_PrintUnformatted(json);

    cJSON_Delete(json);

    if (post_data == NULL) {
        return ESP_ERR_NO_MEM;
    }

    // Przygotowanie adresu API
    char url[256];

    snprintf(
        url,
        sizeof(url),
        "https://api.telegram.org/bot%s/sendMessage",
        TELEGRAM_BOT_TOKEN
    );

    telegram_response_t response = {0};

    // Konfiguracja HTTPS
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .event_handler = telegram_http_event_handler,
        .user_data = &response,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000
    };

    esp_http_client_handle_t client =
        esp_http_client_init(&config);

    if (client == NULL) {
        cJSON_free(post_data);
        return ESP_FAIL;
    }

    esp_http_client_set_header(
        client,
        "Content-Type",
        "application/json"
    );

    esp_http_client_set_post_field(
        client,
        post_data,
        strlen(post_data)
    );

    ESP_LOGI(TAG, "Sending Telegram message");

    // Wysłanie żądania
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK) {

        int status_code =
            esp_http_client_get_status_code(client);

        if (status_code == 200) {

            cJSON *result = cJSON_Parse(response.data);

            cJSON *ok = result != NULL
                ? cJSON_GetObjectItemCaseSensitive(result, "ok")
                : NULL;

            if (cJSON_IsTrue(ok)) {
                ESP_LOGI(TAG, "Telegram message sent successfully");
            } else {
                ESP_LOGE(TAG, "Telegram API rejected the message");
                err = ESP_FAIL;
            }

            if (result != NULL) {
                cJSON_Delete(result);
            }

        } else {
            ESP_LOGE(
                TAG,
                "Telegram HTTP error: %d",
                status_code
            );

            err = ESP_FAIL;
        }

    } else {
        ESP_LOGE(
            TAG,
            "HTTPS request failed: %s",
            esp_err_to_name(err)
        );
    }

    esp_http_client_cleanup(client);
    cJSON_free(post_data);

    return err;
}
