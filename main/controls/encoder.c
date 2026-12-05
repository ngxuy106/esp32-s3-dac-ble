#include "encoder.h"
#include "device_web.h"
#include <stdio.h>

#ifdef ENCODER_HOST_TEST
typedef int esp_err_t;
typedef int nvs_handle_t;
typedef void *QueueHandle_t;
typedef void *SemaphoreHandle_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_STATE (-1)
#define portMAX_DELAY 0
#define ESP_LOGE(tag, fmt, ...) ((void)0)
#define esp_err_to_name(err) "ERR"
#define xSemaphoreTake(s, t) ((void)(s), (void)(t))
#define xSemaphoreGive(s) ((void)(s))
static inline esp_err_t nvs_set_i32(nvs_handle_t h, const char *k, int32_t v) { (void)h; (void)k; (void)v; return ESP_OK; }
static inline esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
#else
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "nvs.h"

#define ENCODER_A PIN_ENC_A
#define ENCODER_B PIN_ENC_B
#define ENCODER_BUTTON PIN_ENC_SW
#define BUTTON_DEBOUNCE_MS 30
#endif

typedef enum { LEFT, RIGHT, CLICK, HOLD } input_event_t;
#ifndef ENCODER_HOST_TEST
static QueueHandle_t events;
static uint8_t previous;
static int quarter_steps;
#endif
static encoder_view_t view;
static int settings[CHANNEL_COUNT][2];
static nvs_handle_t storage;
static bool storage_ready;
static SemaphoreHandle_t settings_lock;

static int bounded(int value, int low, int high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void setting_key(char key[8], int channel, encoder_parameter_t parameter)
{
    key[0] = parameter == FREQUENCY ? 'f' : 'a';
    key[1] = '1' + channel;
    key[2] = 0;
}

int encoder_digit_weight(int digit)
{
    static const int weights[DIGIT_COUNT] = {1000, 100, 10, 1};
    if (digit < 0 || digit >= DIGIT_COUNT) return 0;
    return weights[digit];
}

int encoder_step_frequency(int current_hz, int digit, int delta)
{
    const int weight = encoder_digit_weight(digit);
    return bounded(current_hz + delta * weight, MIN_FREQUENCY_HZ, MAX_FREQUENCY_HZ);
}

static void save_current_setting(int *saved)
{
    if (!view.dirty) {
        view.save_error = false;
        return;
    }
    char key[8];
    setting_key(key, view.channel, view.parameter);
    esp_err_t err = storage_ready ? nvs_set_i32(storage, key, view.value)
                                  : ESP_ERR_INVALID_STATE;
    if (err == ESP_OK) err = nvs_commit(storage);
    view.save_error = err != ESP_OK;
    if (view.save_error) {
        ESP_LOGE("encoder", "Save failed: %s", esp_err_to_name(err));
        return;
    }
    *saved = view.value;
    view.dirty = false;
    device_web_record_channel(view.channel,
        settings[view.channel][FREQUENCY], settings[view.channel][AMPLITUDE], "EC11");
}

static void handle_event(input_event_t event)
{
    int *saved = &settings[view.channel][view.parameter];
    if (event == HOLD) {
        if (view.screen == EDIT_VALUE) {
            if (view.parameter == FREQUENCY) {
                // Keep unsaved frequency live while stepping back to pick another digit.
                view.screen = SELECT_DIGIT;
                view.save_error = false;
                return;
            }
            view.screen = SELECT_PARAMETER;
            view.value = *saved;
        } else if (view.screen == SELECT_DIGIT) {
            view.screen = SELECT_PARAMETER;
            view.value = *saved;
        } else if (view.screen == SELECT_PARAMETER) {
            view.screen = SELECT_CHANNEL;
        }
        view.dirty = false;
        view.save_error = false;
        return;
    }
    if (event == CLICK) {
        switch (view.screen) {
        case SELECT_CHANNEL:
            view.parameter = FREQUENCY;
            view.screen = SELECT_PARAMETER;
            break;
        case SELECT_PARAMETER:
            view.value = *saved;
            view.dirty = false;
            view.save_error = false;
            if (view.parameter == FREQUENCY) {
                view.digit = 0;
                view.screen = SELECT_DIGIT;
            } else {
                view.screen = EDIT_VALUE;
            }
            break;
        case SELECT_DIGIT:
            if (view.digit == DIGIT_SAVE_INDEX) {
                save_current_setting(saved);
            } else {
                view.screen = EDIT_VALUE;
                view.save_error = false;
            }
            break;
        case EDIT_VALUE:
            save_current_setting(saved);
            break;
        }
        return;
    }
    int step = event == RIGHT ? 1 : -1;
    switch (view.screen) {
    case SELECT_CHANNEL:
        view.channel = bounded(view.channel + step, 0, CHANNEL_COUNT - 1);
        break;
    case SELECT_PARAMETER:
        view.parameter = event == RIGHT ? AMPLITUDE : FREQUENCY;
        break;
    case SELECT_DIGIT:
        view.digit = bounded(view.digit + step, 0, DIGIT_SAVE_INDEX);
        break;
    case EDIT_VALUE:
        if (view.parameter == FREQUENCY)
            view.value = encoder_step_frequency(view.value, view.digit, step);
        else
            view.value = bounded(view.value + step, 0, 100);
        view.dirty = view.value != *saved;
        view.save_error = false;
        break;
    }
}

#ifndef ENCODER_HOST_TEST

static void emit(input_event_t event)
{
    xQueueSend(events, &event, 0);
}

static void sample_input(void *arg)
{
    static const int8_t direction[16] = {
         0,-1, 1, 0, 1, 0, 0,-1,-1, 0, 0, 1, 0, 1,-1, 0
    };
    uint8_t current = (gpio_get_level(ENCODER_A) << 1) | gpio_get_level(ENCODER_B);
    quarter_steps += direction[(previous << 2) | current];
    previous = current;
    if (current == 3) {
        // ThegioiIC EC11 20-detent physical phase is inverted relative to A/B Silkscreen.
        if (quarter_steps >= 4) emit(LEFT);
        if (quarter_steps <= -4) emit(RIGHT);
        quarter_steps = 0;
    }

    static bool raw, stable, held;
    static int64_t changed, started;
    int64_t now = esp_timer_get_time() / 1000;
    bool pressed = gpio_get_level(ENCODER_BUTTON) == 0;
    if (pressed != raw) {
        raw = pressed;
        changed = now;
    }
    if (raw != stable && now - changed >= BUTTON_DEBOUNCE_MS) {
        stable = raw;
        if (stable) {
            started = changed;
            held = false;
        } else if (!held) {
            emit(changed - started >= LONG_PRESS_MS ? HOLD : CLICK);
        }
    }
    if (stable && raw && !held && now - started >= LONG_PRESS_MS) {
        held = true;
        emit(HOLD);
    }
}

void encoder_init(void)
{
    settings_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(settings_lock ? ESP_OK : ESP_ERR_NO_MEM);
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << ENCODER_A) | (1ULL << ENCODER_B) | (1ULL << ENCODER_BUTTON),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&config));
    storage_ready = nvs_open("channel_ui", NVS_READWRITE, &storage) == ESP_OK;
    for (int ch = 0; ch < CHANNEL_COUNT; ++ch) {
        for (int p = FREQUENCY; p <= AMPLITUDE; ++p) {
            int32_t value;
            char key[8];
            setting_key(key, ch, p);
            settings[ch][p] = p == FREQUENCY ? 1000 : 0;
            if (storage_ready && nvs_get_i32(storage, key, &value) == ESP_OK) {
                if (p == FREQUENCY && value >= MIN_FREQUENCY_HZ && value <= MAX_FREQUENCY_HZ)
                    settings[ch][p] = value;
                if (p == AMPLITUDE && value >= 0 && value <= 100) settings[ch][p] = value;
            }
        }
    }
    events = xQueueCreate(64, sizeof(input_event_t));
    ESP_ERROR_CHECK(events ? ESP_OK : ESP_ERR_NO_MEM);
    previous = (gpio_get_level(ENCODER_A) << 1) | gpio_get_level(ENCODER_B);
    esp_timer_handle_t timer;
    esp_timer_create_args_t args = {.callback = sample_input, .name = "ec11"};
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, 1000));
}

void encoder_poll(void)
{
    xSemaphoreTake(settings_lock, portMAX_DELAY);
    input_event_t event;
    while (xQueueReceive(events, &event, 0)) handle_event(event);
    xSemaphoreGive(settings_lock);
}

encoder_view_t encoder_view(void)
{
    xSemaphoreTake(settings_lock, portMAX_DELAY);
    encoder_view_t result = view;
    xSemaphoreGive(settings_lock);
    return result;
}
#endif /* ENCODER_HOST_TEST */

int encoder_output_value(int channel, encoder_parameter_t parameter)
{
    if (channel < 0 || channel >= CHANNEL_COUNT || parameter < FREQUENCY || parameter > AMPLITUDE) return 0;
    xSemaphoreTake(settings_lock, portMAX_DELAY);
    int result;
    const bool editing_value = view.screen == EDIT_VALUE ||
                               (view.screen == SELECT_DIGIT && view.parameter == FREQUENCY);
    if (editing_value && view.channel == channel && view.parameter == parameter) {
        result = view.value;
    } else {
        result = settings[channel][parameter];
    }
    xSemaphoreGive(settings_lock);
    return result;
}

#ifndef ENCODER_HOST_TEST
bool encoder_set_channel(int channel, int frequency_hz, int amplitude_percent)
{
    if (channel < 0 || channel >= CHANNEL_COUNT ||
        frequency_hz < MIN_FREQUENCY_HZ || frequency_hz > MAX_FREQUENCY_HZ ||
        amplitude_percent < 0 || amplitude_percent > 100 || !storage_ready) return false;
    xSemaphoreTake(settings_lock, portMAX_DELAY);
    char frequency_key[8], amplitude_key[8];
    setting_key(frequency_key, channel, FREQUENCY);
    setting_key(amplitude_key, channel, AMPLITUDE);
    esp_err_t err = nvs_set_i32(storage, frequency_key, frequency_hz);
    if (err == ESP_OK) err = nvs_set_i32(storage, amplitude_key, amplitude_percent);
    if (err == ESP_OK) err = nvs_commit(storage);
    if (err == ESP_OK) {
        settings[channel][FREQUENCY] = frequency_hz;
        settings[channel][AMPLITUDE] = amplitude_percent;
        if (view.channel == channel) {
            view.value = settings[channel][view.parameter];
            view.dirty = false;
            view.save_error = false;
        }
    }
    xSemaphoreGive(settings_lock);
    return err == ESP_OK;
}
#endif /* ENCODER_HOST_TEST */
