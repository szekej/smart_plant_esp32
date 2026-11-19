#include "sensor.h"

#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"

#define SENSOR_ADC_UNIT       ADC_UNIT_1
#define SENSOR_ADC_CHANNEL    ADC_CHANNEL_6  // GPIO34
#define SENSOR_ADC_ATTEN      ADC_ATTEN_DB_12
#define SENSOR_ADC_BITWIDTH   ADC_BITWIDTH_DEFAULT

static const char *TAG = "SENSOR";

static adc_oneshot_unit_handle_t adc_handle;

esp_err_t sensor_init(void)
{
    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = SENSOR_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };

    esp_err_t err = adc_oneshot_new_unit(&init_config, &adc_handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC initialization failed: %s", esp_err_to_name(err));
        return err;
    }

    adc_oneshot_chan_cfg_t channel_config = {
        .atten = SENSOR_ADC_ATTEN,
        .bitwidth = SENSOR_ADC_BITWIDTH,
    };

    err = adc_oneshot_config_channel(
        adc_handle,
        SENSOR_ADC_CHANNEL,
        &channel_config
    );

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ADC channel configuration failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Sensor initialized on GPIO34");

    return ESP_OK;
}

esp_err_t sensor_read_raw(int *raw_value)
{
    if (raw_value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    return adc_oneshot_read(
        adc_handle,
        SENSOR_ADC_CHANNEL,
        raw_value
    );
}

esp_err_t sensor_read_percentage(int *percentage)
{
    if (percentage == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    int raw_value = 0;
    int total = 0;

    // Średnia z 10 pomiarów
    for (int i = 0; i < 10; i++) {
        esp_err_t err = sensor_read_raw(&raw_value);

        if (err != ESP_OK) {
            return err;
        }

        total += raw_value;
    }

    int average = total / 10;

    // Wykrywanie sygnału bliskiego skrajnym wartościom ADC.
    // Może wskazywać np. na zwarcie lub problem z połączeniem.
    if (average <= 50 || average >= 4090) {
        ESP_LOGE(TAG, "Suspicious ADC value: %d", average);
        return ESP_ERR_INVALID_RESPONSE;
    }

    // Wartości kalibracyjne
    const int DRY_VALUE = 3150;
    const int WET_VALUE = 2500;

    int moisture = ((DRY_VALUE - average) * 100)
                   / (DRY_VALUE - WET_VALUE);

    // Ograniczenie wyniku do zakresu 0–100%
    if (moisture < 0) {
        moisture = 0;
    }

    if (moisture > 100) {
        moisture = 100;
    }

    *percentage = moisture;

    return ESP_OK;
}