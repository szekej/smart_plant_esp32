
#include <stdio.h>
#include <string.h>

#include "telegram.h"
#include "telegram_secrets.h"

#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "cJSON.h"

static const char *TAG = "TELEGRAM";

#define TELEGRAM_RESPONSE_SIZE 512
#define TELEGRAM_QUEUE_LENGTH 10
#define TELEGRAM_MESSAGE_SIZE 256
#define TELEGRAM_TASK_STACK_SIZE 8192
#define TELEGRAM_TASK_PRIORITY 5
#define TELEGRAM_RETRY_COUNT 10
#define TELEGRAM_RETRY_DELAY_MS 5000

typedef struct {
    char data[TELEGRAM_RESPONSE_SIZE];
    size_t length;
} telegram_response_t;

typedef struct {
    char message[TELEGRAM_MESSAGE_SIZE];
} telegram_notification_t;

static QueueHandle_t telegram_queue = NULL;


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


// Wysyłanie pojedynczej wiadomości przez HTTPS
static esp_err_t telegram_send_message(const char *message)
{
    if (message == NULL || message[0] == '\0') {
        ESP_LOGE(TAG, "Message cannot be empty");
        return ESP_ERR_INVALID_ARG;
    }

    wifi_ap_record_t ap_info;

    if (esp_wifi_sta_get_ap_info(&ap_info) != ESP_OK) {
        ESP_LOGW(TAG, "No Wi-Fi connection. Message not sent");
        return ESP_ERR_INVALID_STATE;
    }

    cJSON *json = cJSON_CreateObject();

    if (json == NULL) {
        return ESP_ERR_NO_MEM;
    }

    if (cJSON_AddStringToObject(
            json, "chat_id", TELEGRAM_CHAT_ID) == NULL ||
        cJSON_AddStringToObject(
            json, "text", message) == NULL) {

        cJSON_Delete(json);
        return ESP_ERR_NO_MEM;
    }

    char *post_data = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);

    if (post_data == NULL) {
        return ESP_ERR_NO_MEM;
    }

    char url[256];

    int url_length = snprintf(
        url,
        sizeof(url),
        "https://api.telegram.org/bot%s/sendMessage",
        TELEGRAM_BOT_TOKEN
    );

    if (url_length < 0 || url_length >= sizeof(url)) {
        cJSON_free(post_data);
        return ESP_ERR_INVALID_SIZE;
    }

    telegram_response_t response = {0};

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
            ESP_LOGE(TAG, "Telegram HTTP error: %d", status_code);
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


// Jedno zadanie obsługujące wszystkie powiadomienia
static void telegram_worker_task(void *pvParameters)
{
    telegram_notification_t notification;

    while (1) {
        if (xQueueReceive(
                telegram_queue,
                &notification,
                portMAX_DELAY) != pdTRUE) {
            continue;
        }

        ESP_LOGI(TAG, "Processing notification: %s",
                 notification.message);

        bool sent = false;

        for (int attempt = 1;
             attempt <= TELEGRAM_RETRY_COUNT;
             attempt++) {

            wifi_ap_record_t ap_info;

            if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {
                esp_err_t err =
                    telegram_send_message(notification.message);

                if (err == ESP_OK) {
                    sent = true;
                    break;
                }

                ESP_LOGW(
                    TAG,
                    "Telegram send attempt %d failed: %s",
                    attempt,
                    esp_err_to_name(err)
                );
            } else {
                ESP_LOGW(TAG, "Waiting for Wi-Fi connection");
            }

            if (attempt < TELEGRAM_RETRY_COUNT) {
                vTaskDelay(pdMS_TO_TICKS(TELEGRAM_RETRY_DELAY_MS));
            }
        }

        if (!sent) {
            ESP_LOGE(
                TAG,
                "Notification permanently failed: %s",
                notification.message
            );
        }
    }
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

    telegram_queue = xQueueCreate(
        TELEGRAM_QUEUE_LENGTH,
        sizeof(telegram_notification_t)
    );

    if (telegram_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create Telegram queue");
        return ESP_ERR_NO_MEM;
    }

    BaseType_t task_result = xTaskCreate(
        telegram_worker_task,
        "telegram_worker",
        TELEGRAM_TASK_STACK_SIZE,
        NULL,
        TELEGRAM_TASK_PRIORITY,
        NULL
    );

    if (task_result != pdPASS) {
        vQueueDelete(telegram_queue);
        telegram_queue = NULL;

        ESP_LOGE(TAG, "Failed to create Telegram worker task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Telegram notification module initialized");

    return ESP_OK;
}


// Dodanie wiadomości do kolejki
esp_err_t telegram_notify(const char *message)
{
    if (message == NULL || message[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    if (telegram_queue == NULL) {
        ESP_LOGE(TAG, "Telegram module is not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    telegram_notification_t notification = {0};

    size_t message_length = strlen(message);

    if (message_length >= sizeof(notification.message)) {
        ESP_LOGE(TAG, "Notification message is too long");
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(
        notification.message,
        message,
        message_length + 1
    );

    if (xQueueSend(telegram_queue, &notification, 0) != pdTRUE) {
        ESP_LOGE(TAG, "Telegram queue is full. Notification dropped");
        return ESP_ERR_TIMEOUT;
    }

    ESP_LOGI(TAG, "Notification added to queue");

    return ESP_OK;
}
