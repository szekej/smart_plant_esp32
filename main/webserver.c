#include "webserver.h"

#include "esp_http_server.h"
#include "esp_log.h"

#include "sensor.h"
#include "pump.h"
#include "history.h"
#include "watering.h"
#include "wifi_config.h"
#include "cJSON.h"

#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include <stdbool.h>

extern const uint8_t app_js_start[] asm("_binary_app_js_start");
extern const uint8_t app_js_end[] asm("_binary_app_js_end");

extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");

static const char *TAG = "WEBSERVER";

/* =========================
   STRONA GŁÓWNA
   ========================= */
static esp_err_t root_handler(httpd_req_t *req)
{
    const char *html =
        "<!DOCTYPE html>"
        "<html lang='pl'>"
        "<head>"
        "<meta charset='UTF-8'>"
        "<meta name='viewport' content='width=device-width, initial-scale=1.0'>"
        "<title>Smart Plant</title>"
        "<link rel='stylesheet' href='/style.css'>"
        "</head>"

        "<body>"
        "<main class='dashboard'>"

        "<header class='header'>"
        "<div>"
        "<h1>Smart Plant</h1>"
        "<p>Inteligentny system monitorowania rośliny</p>"
        "</div>"
        "<div class='connection'>"
        "<span class='status-dot'></span>"
        "<span>ESP32</span>"
        "</div>"
        "</header>"

        "<nav class='tabs' role='tablist' aria-label='Nawigacja główna'>"
        "<button class='tab-button active' type='button' role='tab' "
        "id='tab-button-dashboard' data-tab-target='dashboard' "
        "aria-controls='tab-dashboard' aria-selected='true'>"
        "Dashboard"
        "</button>"
        "<button class='tab-button' type='button' role='tab' "
        "id='tab-button-history' data-tab-target='history' "
        "aria-controls='tab-history' aria-selected='false'>"
        "Historia"
        "</button>"
        "<button class='tab-button' type='button' role='tab' "
        "id='tab-button-settings' data-tab-target='settings' "
        "aria-controls='tab-settings' aria-selected='false'>"
        "Ustawienia"
        "</button>"
        "</nav>"

        "<section class='tab-panel' id='tab-dashboard' "
        "role='tabpanel' aria-labelledby='tab-button-dashboard'>"

        "<section class='stats-grid'>"

        "<article class='card stat-card'>"
        "<div class='card-heading'>"
        "<span>Wilgotność gleby</span>"
        "<span class='card-icon'>💧</span>"
        "</div>"
        "<div class='moisture-value' id='moisture'>--%</div>"
        "<p class='muted' id='status'>Oczekiwanie na pomiar...</p>"
        "</article>"

        "<article class='card stat-card'>"
        "<div class='card-heading'>"
        "<span>Status pompy</span>"
        "<span class='card-icon'>🌱</span>"
        "</div>"
        "<div class='pump-value' id='pumpState'>OFF</div>"
        "<p class='muted' id='pumpStatus'>Pompa nieaktywna</p>"
        "</article>"

        "</section>"

        "<section class='card control-card'>"
        "<div class='section-heading'>"
        "<div>"
        "<h2>Sterowanie pompą</h2>"
        "<p class='muted'>Ręczne nawadnianie</p>"
        "</div>"
        "</div>"
        "<div class='button-group'>"
        "<button class='btn btn-start' onclick='startPump()'>"
        "Podlej roślinę · 3 sekundy"
        "</button>"
        "<button class='btn btn-stop' onclick='stopPump()'>"
        "Zatrzymaj pompę"
        "</button>"
        "</div>"
        "</section>"

        "<section class='card control-card'>"
        "<div class='section-heading'>"
        "<div>"
        "<h2>Automatyczne podlewanie</h2>"
        "<p class='muted'>Konfiguracja nawadniania</p>"
        "</div>"
        "</div>"

        "<p id='wateringMode' class='muted'>"
        "Odczytywanie trybu..."
        "</p>"

        "<div class='watering-runtime'>"
        "<div class='runtime-heading'>"
        "<span>Aktualny stan systemu</span>"
        "<span class='live-label'>LIVE</span>"
        "</div>"
        "<p id='wateringRuntimeState' class='runtime-state'>"
        "Oczekiwanie na status..."
        "</p>"
        "<p id='wateringRemaining' class='muted runtime-timer'></p>"
        "</div>"

        "<label class='watering-toggle'>"
        "<input type='checkbox' id='wateringEnabled'>"
        "<span>Włącz automatykę podlewania</span>"
        "</label>"

        "<div class='threshold-grid'>"
        "<label>"
        "Próg rozpoczęcia (%)"
        "<input type='number' id='startThreshold' min='0' max='99' value='30'>"
        "</label>"
        "<label>"
        "Próg zakończenia (%)"
        "<input type='number' id='stopThreshold' min='1' max='100' value='40'>"
        "</label>"
        "</div>"

        "<button class='btn btn-start watering-save' "
        "onclick='saveWateringConfig()'>"
        "Zapisz konfigurację"
        "</button>"

        "<p class='muted' id='wateringStatus'>"
        "Oczekiwanie na konfigurację..."
        "</p>"
        "</section>"

        "</section>"

        "<section class='tab-panel' id='tab-history' role='tabpanel' "
        "aria-labelledby='tab-button-history' hidden>"

        "<section class='card chart-card'>"
        "<div class='section-heading'>"
        "<div>"
        "<h2>Historia wilgotności</h2>"
        "<p class='muted'>Ostatnie 60 pomiarów</p>"
        "</div>"
        "<span class='live-label'>LIVE</span>"
        "</div>"
        "<div class='chart-container'>"
        "<canvas id='historyChart'></canvas>"
        "</div>"
        "<p class='muted chart-info' id='historyStatus'>"
        "Oczekiwanie na dane..."
        "</p>"
        "<button class='btn btn-stop' onclick='clearHistory()'>"
        "Wyczyść historię pomiarów"
        "</button>"
        "</section>"

        "</section>"

        "<section class='tab-panel' id='tab-settings' role='tabpanel' "
        "aria-labelledby='tab-button-settings' hidden>"

        "<section class='card control-card'>"
        "<div class='section-heading'>"
        "<div>"
        "<h2>Konfiguracja Wi-Fi</h2>"
        "<p class='muted'>Połączenie ESP32 z internetem</p>"
        "</div>"
        "</div>"

        "<div class='wifi-network'>"
        "<h3>Router domowy</h3>"
        "<label for='routerSsid'>Nazwa sieci (SSID)</label>"
        "<input type='text' id='routerSsid' maxlength='32' "
        "placeholder='Nazwa routera' autocomplete='off'>"
        "<label for='routerPassword'>Hasło</label>"
        "<input type='password' id='routerPassword' maxlength='63' "
        "placeholder='Hasło do routera' autocomplete='new-password'>"
        "</div>"

        "<div class='wifi-network'>"
        "<h3>Hotspot telefonu</h3>"
        "<label for='hotspotSsid'>Nazwa sieci (SSID)</label>"
        "<input type='text' id='hotspotSsid' maxlength='32' "
        "placeholder='Nazwa hotspotu' autocomplete='off'>"
        "<label for='hotspotPassword'>Hasło</label>"
        "<input type='password' id='hotspotPassword' maxlength='63' "
        "placeholder='Hasło do hotspotu' autocomplete='new-password'>"
        "</div>"

        "<p class='muted wifi-info'>"
        "Puste SSID i hasło oznaczają wyłączenie danej sieci. "
        "Po zapisaniu konfiguracji wymagany jest restart ESP32."
        "</p>"

        "<button class='btn btn-start' onclick='saveWifiConfig()'>"
        "Zapisz konfigurację Wi-Fi"
        "</button>"

        "<p class='muted' id='wifiStatus'>"
        "Konfiguracja nie została jeszcze zapisana."
        "</p>"
        "</section>"

        "</section>"

        "<footer>"
        "Smart Plant · ESP32 IoT"
        "</footer>"

        "</main>"
        "<script src='/app.js'></script>"
        "</body>"
        "</html>";

    httpd_resp_set_type(req, "text/html; charset=UTF-8");

    return httpd_resp_send(
        req,
        html,
        HTTPD_RESP_USE_STRLEN
    );
}


/* =========================
   ODCZYT WILGOTNOŚCI
   GET /api/moisture
   ========================= */

static esp_err_t moisture_handler(httpd_req_t *req)
{
    int percentage = 0;

    esp_err_t err = sensor_read_percentage(&percentage);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Moisture sensor read failed");

        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "Sensor read failed"
        );

        return ESP_FAIL;
    }

    char response[64];

    snprintf(
        response,
        sizeof(response),
        "{\"moisture\": %d}",
        percentage
    );

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        response,
        HTTPD_RESP_USE_STRLEN
    );
}


/* =========================
   HISTORIA POMIARÓW
   GET /api/history
   ========================= */

static esp_err_t history_handler(httpd_req_t *req)
{
    int values[HISTORY_CAPACITY];
    int64_t timestamps[HISTORY_CAPACITY];

    size_t count = history_get_persistent(
        values,
        timestamps,
        HISTORY_CAPACITY
    );

    // Bufor odpowiedzi JSON w pamięci dynamicznej
    size_t buffer_size = 2500;
    char *response = malloc(buffer_size);

    if (response == NULL) {
        ESP_LOGE(TAG, "History response allocation failed");

        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "Memory allocation failed"
        );

        return ESP_FAIL;
    }

    int offset = snprintf(
        response,
        buffer_size,
        "{\"count\":%u,\"history\":[",
        (unsigned int)count
    );

    for (size_t i = 0; i < count; i++) {

        int written = snprintf(
            response + offset,
            buffer_size - offset,
            "%s{\"moisture\":%d,\"time\":%lu}",
            i > 0 ? "," : "",
            values[i],
            (unsigned long)timestamps[i]
        );

        if (written < 0 || (size_t)written >= buffer_size - offset) {
            free(response);
            ESP_LOGE(TAG, "History JSON buffer overflow");

            httpd_resp_send_err(
                req,
                HTTPD_500_INTERNAL_SERVER_ERROR,
                "History response too large"
            );

            return ESP_FAIL;
        }

        offset += written;
    }

    snprintf(
        response + offset,
        buffer_size - offset,
        "]}"
    );

    httpd_resp_set_type(req, "application/json");

    esp_err_t err = httpd_resp_send(
        req,
        response,
        HTTPD_RESP_USE_STRLEN
    );

    free(response);

    return err;
}

/* =========================
   CZYSZCZENIE HISTORII POMIARÓW
   POST /api/history/clear
   ========================= */

static esp_err_t history_clear_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "History clear request received");

    esp_err_t err = history_clear();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "History clear failed: %s",
                 esp_err_to_name(err));

        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "Failed to clear history"
        );

        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "History cleared successfully");

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        "{\"status\":\"cleared\"}",
        HTTPD_RESP_USE_STRLEN
    );
}

/* =========================
   KONFIGURACJA PODLEWANIA
   GET  /api/watering/config
   POST /api/watering/config
   ========================= */

// Odczytuje wartość liczbową z formularza URL-encoded.
// Przykład: enabled=1&start_threshold=30&stop_threshold=40
static bool get_form_int(
    const char *body,
    const char *key,
    int *value
)
{
    char search_key[40];

    snprintf(search_key, sizeof(search_key), "%s=", key);

    const char *position = strstr(body, search_key);

    if (position == NULL) {
        return false;
    }

    // Parametr musi zaczynać się na początku tekstu lub po '&'.
    if (position != body && *(position - 1) != '&') {
        return false;
    }

    position += strlen(search_key);

    char *end = NULL;
    long parsed = strtol(position, &end, 10);

    if (end == position || (*end != '&' && *end != '\0')) {
        return false;
    }

    if (parsed < -2147483647L - 1 || parsed > 2147483647L) {
        return false;
    }

    *value = (int)parsed;
    return true;
}

static esp_err_t watering_config_get_handler(httpd_req_t *req)
{
    watering_config_t config;
    watering_get_config(&config);

    char response[160];

    snprintf(
        response,
        sizeof(response),
        "{"
        "\"enabled\":%s,"
        "\"dry_run\":%s,"
        "\"start_threshold\":%d,"
        "\"stop_threshold\":%d"
        "}",
        config.enabled ? "true" : "false",
        config.dry_run ? "true" : "false",
        config.start_threshold,
        config.stop_threshold
    );

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        response,
        HTTPD_RESP_USE_STRLEN
    );
}

/* =========================
   STATUS AUTOMATYCZNEGO PODLEWANIA
   GET /api/watering/status
   ========================= */

static const char *watering_state_to_string(watering_state_t state)
{
    switch (state) {
        case WATERING_STATE_IDLE:
            return "IDLE";

        case WATERING_STATE_WATERING:
            return "WATERING";

        case WATERING_STATE_SOAKING:
            return "SOAKING";

        case WATERING_STATE_COOLDOWN:
            return "COOLDOWN";

        default:
            return "UNKNOWN";
    }
}

static esp_err_t watering_status_handler(httpd_req_t *req)
{
    watering_status_t status;

    watering_get_status(&status);

    char response[192];

    snprintf(
        response,
        sizeof(response),
        "{"
        "\"enabled\":%s,"
        "\"dry_run\":%s,"
        "\"state\":\"%s\","
        "\"remaining_seconds\":%d"
        "}",
        status.enabled ? "true" : "false",
        status.dry_run ? "true" : "false",
        watering_state_to_string(status.state),
        status.remaining_seconds
    );

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        response,
        HTTPD_RESP_USE_STRLEN
    );
}

static esp_err_t watering_config_post_handler(httpd_req_t *req)
{
    // Ograniczamy wielkość przyjmowanego formularza.
    if (req->content_len <= 0 || req->content_len >= 128) {
        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Invalid request size"
        );
        return ESP_FAIL;
    }

    char body[128];

    int received = 0;

    while (received < req->content_len) {
        int result = httpd_req_recv(
            req,
            body + received,
            req->content_len - received
        );

        if (result <= 0) {
            httpd_resp_send_err(
                req,
                HTTPD_400_BAD_REQUEST,
                "Failed to receive request body"
            );
            return ESP_FAIL;
        }

        received += result;
    }

    body[received] = '\0';

    int enabled;
    int start_threshold;
    int stop_threshold;

    if (!get_form_int(body, "enabled", &enabled) ||
        !get_form_int(body, "start_threshold", &start_threshold) ||
        !get_form_int(body, "stop_threshold", &stop_threshold) ||
        (enabled != 0 && enabled != 1)) {

        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Invalid configuration parameters"
        );
        return ESP_FAIL;
    }

    esp_err_t err = watering_set_config(
        enabled == 1,
        start_threshold,
        stop_threshold
    );

    if (err != ESP_OK) {
        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Invalid moisture thresholds"
        );
        return ESP_FAIL;
    }

    watering_config_t config;
    watering_get_config(&config);

    char response[160];

    snprintf(
        response,
        sizeof(response),
        "{"
        "\"status\":\"saved\","
        "\"enabled\":%s,"
        "\"dry_run\":%s,"
        "\"start_threshold\":%d,"
        "\"stop_threshold\":%d"
        "}",
        config.enabled ? "true" : "false",
        config.dry_run ? "true" : "false",
        config.start_threshold,
        config.stop_threshold
    );

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        response,
        HTTPD_RESP_USE_STRLEN
    );
}


/* =========================
   URUCHOMIENIE POMPY
   POST /api/pump/start
   ========================= */

static esp_err_t pump_start_handler(httpd_req_t *req)
{
    esp_err_t err = pump_start(3000);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Pump start failed");

        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "Pump start failed"
        );

        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Pump started for 3 seconds");

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        "{\"status\":\"started\"}",
        HTTPD_RESP_USE_STRLEN
    );
}


/* =========================
   ZATRZYMANIE POMPY
   POST /api/pump/stop
   ========================= */

static esp_err_t pump_stop_handler(httpd_req_t *req)
{
    esp_err_t err = pump_stop();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Pump stop failed");

        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "Pump stop failed"
        );

        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Pump stopped");

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        "{\"status\":\"stopped\"}",
        HTTPD_RESP_USE_STRLEN
    );
}

static esp_err_t style_css_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/css");

    size_t css_size = style_css_end - style_css_start - 1;

    return httpd_resp_send(
        req,
        (const char *)style_css_start,
        css_size
    );
}

static esp_err_t app_js_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/javascript");

    size_t js_size = app_js_end - app_js_start - 1;

    return httpd_resp_send(
        req,
        (const char *)app_js_start,
        js_size
    );
}

static esp_err_t time_sync_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "Time sync request received");
    if (req->content_len <= 0 || req->content_len >= 64) {
        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Invalid request size"
        );
        return ESP_FAIL;
    }

    char body[64];
    int received = 0;

    while (received < req->content_len) {
        int result = httpd_req_recv(
            req,
            body + received,
            req->content_len - received
        );

        if (result <= 0) {
            httpd_resp_send_err(
                req,
                HTTPD_400_BAD_REQUEST,
                "Failed to receive request body"
            );
            return ESP_FAIL;
        }

        received += result;
    }

    body[received] = '\0';

    // Oczekiwany format: timestamp=1794913200
    const char *prefix = "timestamp=";

    if (strncmp(body, prefix, strlen(prefix)) != 0) {
        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Missing timestamp"
        );
        return ESP_FAIL;
    }

    char *end = NULL;
    long long timestamp = strtoll(
        body + strlen(prefix),
        &end,
        10
    );

    if (end == body + strlen(prefix) ||
        *end != '\0' ||
        timestamp < 1767225600LL ||
        timestamp > 4102444800LL) {

        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Invalid timestamp"
        );
        return ESP_FAIL;
    }

    struct timeval tv = {
        .tv_sec = (time_t)timestamp,
        .tv_usec = 0
    };

    if (settimeofday(&tv, NULL) != 0) {
        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "Failed to set system time"
        );
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "System time synchronized: %lld", timestamp);

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_send(
        req,
        "{\"status\":\"synchronized\"}",
        HTTPD_RESP_USE_STRLEN
    );
}

static esp_err_t wifi_config_post_handler(httpd_req_t *req)
{
    char body[1024];

    // Ograniczamy rozmiar żądania, żeby nie zużywać nadmiernie pamięci ESP32.
    if (req->content_len <= 0 || req->content_len >= sizeof(body)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Invalid request body size");
        return ESP_FAIL;
    }

    // Odbieramy całe body — jedno wywołanie recv nie musi odebrać wszystkiego.
    int total_received = 0;

    while (total_received < req->content_len) {
        int received = httpd_req_recv(
            req,
            body + total_received,
            req->content_len - total_received
        );

        if (received <= 0) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                "Failed to receive request body");
            return ESP_FAIL;
        }

        total_received += received;
    }

    body[total_received] = '\0';

    // Parsowanie JSON.
    cJSON *root = cJSON_Parse(body);

    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Invalid JSON");
        return ESP_FAIL;
    }

    // Pobranie pól z JSON.
    cJSON *router_ssid = cJSON_GetObjectItemCaseSensitive(root, "router_ssid");
    cJSON *router_password = cJSON_GetObjectItemCaseSensitive(root, "router_password");
    cJSON *hotspot_ssid = cJSON_GetObjectItemCaseSensitive(root, "hotspot_ssid");
    cJSON *hotspot_password = cJSON_GetObjectItemCaseSensitive(root, "hotspot_password");

    // Wszystkie pola muszą być tekstami.
    if (!cJSON_IsString(router_ssid) ||
        !cJSON_IsString(router_password) ||
        !cJSON_IsString(hotspot_ssid) ||
        !cJSON_IsString(hotspot_password)) {

        cJSON_Delete(root);

        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Missing or invalid Wi-Fi fields");
        return ESP_FAIL;
    }

    // Długości SSID i haseł.
    size_t router_ssid_len = strlen(router_ssid->valuestring);
    size_t router_password_len = strlen(router_password->valuestring);
    size_t hotspot_ssid_len = strlen(hotspot_ssid->valuestring);
    size_t hotspot_password_len = strlen(hotspot_password->valuestring);

    if (router_ssid_len > WIFI_SSID_MAX_LEN ||
        router_password_len > WIFI_PASSWORD_MAX_LEN ||
        hotspot_ssid_len > WIFI_SSID_MAX_LEN ||
        hotspot_password_len > WIFI_PASSWORD_MAX_LEN) {

        cJSON_Delete(root);

        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "SSID or password is too long");
        return ESP_FAIL;
    }

    // Pusta nazwa sieci oznacza wyłączenie danego połączenia.
    // Dla skonfigurowanej sieci wymagamy hasła WPA/WPA2 (8–63 znaki).
    bool router_valid =
        (router_ssid_len == 0 && router_password_len == 0) ||
        (router_ssid_len > 0 &&
         router_password_len >= 8 &&
         router_password_len <= 63);

    bool hotspot_valid =
        (hotspot_ssid_len == 0 && hotspot_password_len == 0) ||
        (hotspot_ssid_len > 0 &&
         hotspot_password_len >= 8 &&
         hotspot_password_len <= 63);

    if (!router_valid || !hotspot_valid) {
        cJSON_Delete(root);

        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Each configured network needs a password of 8-63 characters");
        return ESP_FAIL;
    }

    // Przygotowanie struktury do zapisu w NVS.
    wifi_credentials_t config = {0};

    snprintf(config.router_ssid, sizeof(config.router_ssid),
             "%s", router_ssid->valuestring);

    snprintf(config.router_password, sizeof(config.router_password),
             "%s", router_password->valuestring);

    snprintf(config.hotspot_ssid, sizeof(config.hotspot_ssid),
             "%s", hotspot_ssid->valuestring);

    snprintf(config.hotspot_password, sizeof(config.hotspot_password),
             "%s", hotspot_password->valuestring);

    cJSON_Delete(root);

    // Zapis konfiguracji.
    esp_err_t err = wifi_config_save(&config);

    if (err != ESP_OK) {
        ESP_LOGE("WEB_SERVER", "Failed to save Wi-Fi configuration: %s",
                 esp_err_to_name(err));

        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Failed to save Wi-Fi configuration");
        return ESP_FAIL;
    }

    ESP_LOGI("WEB_SERVER", "Wi-Fi configuration saved");

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req,
                       "{\"status\":\"saved\",\"restart_required\":true}");

    return ESP_OK;
}

/* =========================
   URUCHOMIENIE SERWERA HTTP
   ========================= */


esp_err_t webserver_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 13;
    httpd_handle_t server = NULL;

    esp_err_t err = httpd_start(&server, &config);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP server start failed: %s", esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t wifi_config_post_uri = {
        .uri = "/api/wifi/config",
        .method = HTTP_POST,
        .handler = wifi_config_post_handler,
        .user_ctx = NULL
    };
    err = httpd_register_uri_handler(server, &wifi_config_post_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi config URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* Plik JavaScript */

    httpd_uri_t app_js_uri = {
        .uri = "/app.js",
        .method = HTTP_GET,
        .handler = app_js_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &app_js_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "JavaScript URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* Plik CSS */
    httpd_uri_t style_css_uri = {
        .uri = "/style.css",
        .method = HTTP_GET,
        .handler = style_css_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &style_css_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "CSS URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* Strona główna */

    httpd_uri_t root_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = root_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &root_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Root URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* API wilgotności */

    httpd_uri_t moisture_uri = {
        .uri = "/api/moisture",
        .method = HTTP_GET,
        .handler = moisture_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &moisture_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Moisture URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* API uruchamiania pompy */

    httpd_uri_t pump_start_uri = {
        .uri = "/api/pump/start",
        .method = HTTP_POST,
        .handler = pump_start_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &pump_start_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Pump start URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* API zatrzymywania pompy */

    httpd_uri_t pump_stop_uri = {
        .uri = "/api/pump/stop",
        .method = HTTP_POST,
        .handler = pump_stop_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &pump_stop_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Pump stop URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* API historii pomiarów */

    httpd_uri_t history_uri = {
        .uri = "/api/history",
        .method = HTTP_GET,
        .handler = history_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &history_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "History URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* API czyszczenia historii pomiarów */

    httpd_uri_t history_clear_uri = {
        .uri = "/api/history/clear",
        .method = HTTP_POST,
        .handler = history_clear_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &history_clear_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "History clear URI registration failed");
        httpd_stop(server);
        return err;
    }

    /* API konfiguracji automatycznego podlewania */

    httpd_uri_t watering_config_get_uri = {
        .uri = "/api/watering/config",
        .method = HTTP_GET,
        .handler = watering_config_get_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &watering_config_get_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Watering config GET registration failed");
        httpd_stop(server);
        return err;
    }

    httpd_uri_t watering_config_post_uri = {
        .uri = "/api/watering/config",
        .method = HTTP_POST,
        .handler = watering_config_post_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &watering_config_post_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Watering config POST registration failed");
        httpd_stop(server);
        return err;
    }

    /* API statusu automatycznego podlewania */

    httpd_uri_t watering_status_uri = {
        .uri = "/api/watering/status",
        .method = HTTP_GET,
        .handler = watering_status_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &watering_status_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Watering status URI registration failed");
        httpd_stop(server);
        return err;
    }

    httpd_uri_t time_sync_uri = {
        .uri = "/api/time/sync",
        .method = HTTP_POST,
        .handler = time_sync_handler,
        .user_ctx = NULL
    };

    err = httpd_register_uri_handler(server, &time_sync_uri);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Time sync URI registration failed");
        httpd_stop(server);
        return err;
    }

    ESP_LOGI(TAG, "HTTP server started");
    ESP_LOGI(TAG, "Registered 13 HTTP endpoints");

    return ESP_OK;
}
