#include "oled_test.h"
#include "board_pins.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

#define WIDTH 128
#define HEIGHT 64

static const char *TAG = "oled_test";
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t display;
static uint8_t frame[WIDTH * HEIGHT / 8];
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
    bool ble;
    bool wifi;
    encoder_view_t view;
    int freqs[CHANNEL_COUNT];
    int amps[CHANNEL_COUNT];
    bool valid;
} pending_state;
static TaskHandle_t oled_task_handle;

static const uint8_t glyphs[][5] = {
    {0x7e,0x11,0x11,0x11,0x7e}, /* A */
    {0x7f,0x49,0x49,0x49,0x36}, /* B */
    {0x3e,0x41,0x41,0x41,0x22}, /* C */
    {0x7f,0x41,0x41,0x22,0x1c}, /* D */
    {0x7f,0x49,0x49,0x49,0x41}, /* E */
    {0x7f,0x09,0x09,0x09,0x01}, /* F */
    {0x3e,0x41,0x49,0x49,0x7a}, /* G */
    {0x7f,0x08,0x08,0x08,0x7f}, /* H */
    {0x00,0x41,0x7f,0x41,0x00}, /* I */
    {0x7f,0x08,0x14,0x22,0x41}, /* K */
    {0x7f,0x40,0x40,0x40,0x40}, /* L */
    {0x7f,0x02,0x0c,0x02,0x7f}, /* M */
    {0x7f,0x04,0x08,0x10,0x7f}, /* N */
    {0x3e,0x41,0x41,0x41,0x3e}, /* O */
    {0x7f,0x09,0x09,0x09,0x06}, /* P */
    {0x3e,0x41,0x51,0x21,0x5e}, /* Q */
    {0x7f,0x09,0x19,0x29,0x46}, /* R */
    {0x46,0x49,0x49,0x49,0x31}, /* S */
    {0x01,0x01,0x7f,0x01,0x01}, /* T */
    {0x1f,0x20,0x40,0x20,0x1f}, /* V */
    {0x7f,0x20,0x18,0x20,0x7f}, /* W */
    {0x63,0x14,0x08,0x14,0x63}, /* X */
    {0x61,0x51,0x49,0x45,0x43}, /* Z */
    {0x00,0x00,0x00,0x00,0x00}, /* space */
    {0x3e,0x51,0x49,0x45,0x3e}, /* 0 */
    {0x00,0x42,0x7f,0x40,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46}, /* 2 */
    {0x21,0x41,0x45,0x4b,0x31}, /* 3 */
    {0x18,0x14,0x12,0x7f,0x10}, /* 4 */
    {0x27,0x45,0x45,0x45,0x39}, /* 5 */
    {0x3c,0x4a,0x49,0x49,0x30}, /* 6 */
    {0x01,0x71,0x09,0x05,0x03}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36}, /* 8 */
    {0x06,0x49,0x49,0x29,0x1e}, /* 9 */
    {0x04,0x04,0x04,0x04,0x04}, /* - */
    {0x00,0x36,0x36,0x00,0x00}, /* : */
    {0x63,0x13,0x08,0x64,0x63}, /* % */
    {0x14,0x08,0x3e,0x08,0x14}, /* * */
    {0x00,0x41,0x22,0x14,0x08}, /* > */
    {0x04,0x02,0x01,0x02,0x04}  /* ^ */
};
static const char letters[] = "ABCDEFGHIKLMNOPQRSTVWXZ 0123456789-:%*>^";
_Static_assert(sizeof(glyphs) / sizeof(glyphs[0]) == sizeof(letters) - 1, "glyph table mismatch");

static void pixel(int x, int y)
{
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT) return;
    frame[x + (y / 8) * WIDTH] |= 1u << (y % 8);
}

static void hline(int y)
{
    for (int x = 0; x < WIDTH; ++x) pixel(x, y);
}

static void label_scaled(int x, int y, const char *s, int scale)
{
    for (; *s; s++, x += 6 * scale) {
        const char *p = strchr(letters, *s);
        if (!p) continue;
        const uint8_t *g = glyphs[p - letters];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (1u << row)) {
                    for (int dx = 0; dx < scale; dx++)
                        for (int dy = 0; dy < scale; dy++)
                            pixel(x + col * scale + dx, y + row * scale + dy);
                }
            }
        }
    }
}

static void label(int x, int y, const char *s)
{
    label_scaled(x, y, s, 1);
}

static esp_err_t send_cmd(const uint8_t *cmd, size_t count)
{
    uint8_t data[32] = {0};
    if (count + 1 > sizeof(data)) return ESP_ERR_INVALID_SIZE;
    memcpy(data + 1, cmd, count);
    return i2c_master_transmit(display, data, count + 1, 100);
}

static bool state_equal(bool ble, bool wifi, encoder_view_t a, const int af[CHANNEL_COUNT], const int aa[CHANNEL_COUNT],
                        bool lb, bool lw, encoder_view_t b, const int bf[CHANNEL_COUNT], const int ba[CHANNEL_COUNT])
{
    return ble == lb && wifi == lw &&
           a.screen == b.screen && a.channel == b.channel &&
           a.parameter == b.parameter && a.digit == b.digit &&
           a.value == b.value && a.dirty == b.dirty && a.save_error == b.save_error &&
           memcmp(af, bf, sizeof(int) * CHANNEL_COUNT) == 0 &&
           memcmp(aa, ba, sizeof(int) * CHANNEL_COUNT) == 0;
}

static bool render_and_flush(bool ble, bool wifi, encoder_view_t view,
                             const int freqs[CHANNEL_COUNT], const int amps[CHANNEL_COUNT])
{
    memset(frame, 0, sizeof(frame));
    char line[24];
    const int ch = view.channel;

    if (view.screen == SELECT_CHANNEL) {
        label(0, 0, "CH SELECT");
        hline(8);
        for (int i = 0; i < CHANNEL_COUNT; ++i) {
            snprintf(line, sizeof(line), "%cCH%d %5dHZ %3d%%",
                     i == ch ? '>' : ' ', i + 1, freqs[i], amps[i]);
            label(0, 11 + i * 10, line);
        }
    } else if (view.screen == SELECT_PARAMETER) {
        snprintf(line, sizeof(line), "CH%d PARAM", ch + 1);
        label(0, 0, line);
        hline(8);
        label(0, 13, view.parameter == FREQUENCY ? ">FREQ    AMP" : " FREQ   >AMP");
        snprintf(line, sizeof(line), "FREQ: %5d HZ", freqs[ch]);
        label(0, 26, line);
        snprintf(line, sizeof(line), "AMP :   %3d %%", amps[ch]);
        label(0, 37, line);
    } else if (view.screen == SELECT_DIGIT ||
               (view.screen == EDIT_VALUE && view.parameter == FREQUENCY)) {
        const bool picking = view.screen == SELECT_DIGIT;
        snprintf(line, sizeof(line), picking ? "CH%d FREQ POS" : "CH%d EDIT FREQ", ch + 1);
        label(0, 0, line);
        hline(8);
        snprintf(line, sizeof(line), "%04d HZ%s", view.value, view.dirty ? " *" : "");
        label_scaled(0, 12, line, 2);
        if (view.digit < DIGIT_COUNT) {
            if (picking) {
                label_scaled(view.digit * 12, 27, "^", 2);
            } else {
                const int x0 = view.digit * 12;
                for (int dx = 0; dx < 10; ++dx) {
                    pixel(x0 + dx, 28);
                    pixel(x0 + dx, 29);
                }
                label(x0 + 2, 30, "^");
            }
        }
        if (picking) {
            if (view.digit < DIGIT_COUNT) {
                snprintf(line, sizeof(line), "STEP:X%-4d    SAVE",
                         encoder_digit_weight(view.digit));
            } else {
                snprintf(line, sizeof(line), "STEP:---     >SAVE");
            }
            label(0, 35, line);
            label(0, 44, view.save_error ? "SAVE ERR - HOLD:BACK"
                         : view.digit == DIGIT_SAVE_INDEX ? "CLICK:SAVE HOLD:BACK"
                         : "CLICK:EDIT HOLD:BACK");
        } else {
            snprintf(line, sizeof(line), "X%-4d   AMP:%3d %%",
                     encoder_digit_weight(view.digit), amps[ch]);
            label(0, 35, line);
            label(0, 44, view.save_error ? "SAVE ERR - HOLD:BACK"
                         : view.dirty ? "CLICK:SAVE HOLD:POS" : "HOLD:POS");
        }
    } else {
        snprintf(line, sizeof(line), "CH%d EDIT AMP", ch + 1);
        label(0, 0, line);
        hline(8);
        snprintf(line, sizeof(line), "%d %%%s", view.value, view.dirty ? " *" : "");
        label_scaled(0, 15, line, 2);
        snprintf(line, sizeof(line), "FREQ: %5d HZ", freqs[ch]);
        label(0, 35, line);
        label(0, 44, view.save_error ? "SAVE ERR - HOLD:BACK"
                     : view.dirty ? "CLICK:SAVE HOLD:BACK" : "HOLD:BACK");
    }

    hline(53);
    label(0, 56, ble ? "BLE ON" : "BLE OFF");
    label(64, 56, wifi ? "WIFI ON" : "WIFI OFF");

    const uint8_t area[] = {0x21, 0, 127, 0x22, 0, 7};
    esp_err_t err = send_cmd(area, sizeof(area));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "OLED area cmd failed: %s", esp_err_to_name(err));
        return false;
    }
    uint8_t packet[17] = {0x40};
    for (size_t i = 0; i < sizeof(frame); i += 16) {
        memcpy(packet + 1, frame + i, 16);
        err = i2c_master_transmit(display, packet, sizeof(packet), 100);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "OLED data chunk %u failed: %s", (unsigned)i, esp_err_to_name(err));
            return false;
        }
    }
    return true;
}

static esp_err_t oled_send_init_sequence(i2c_master_bus_handle_t handle)
{
    // SSD1306 128x64 (0.96"): send per-command chunks with charge-pump settle and retry.
    static const uint8_t cmds[][2] = {
        {1, 0xae}, {2, 0xd5}, {0, 0x80}, {2, 0xa8}, {0, 0x3f},
        {2, 0xd3}, {0, 0x00}, {1, 0x40}, {2, 0x8d}, {0, 0x14},
        {2, 0x20}, {0, 0x00}, {1, 0xa1}, {1, 0xc8}, {2, 0xda}, {0, 0x12},
        {2, 0x81}, {0, 0x8f}, {2, 0xd9}, {0, 0xf1}, {2, 0xdb}, {0, 0x40},
        {1, 0xa4}, {1, 0xa6}, {1, 0xaf}
    };
    esp_err_t init_result = ESP_OK;
    for (int attempt = 0; attempt < 3; ++attempt) {
        init_result = ESP_OK;
        for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); ) {
            const uint8_t n = cmds[i][0];
            uint8_t buf[2] = { cmds[i][1], (n == 2) ? cmds[i + 1][1] : 0 };
            init_result = send_cmd(buf, n);
            if (init_result != ESP_OK) break;
            if (buf[0] == 0x8d) vTaskDelay(pdMS_TO_TICKS(20));
            if (buf[0] == 0xaf) vTaskDelay(pdMS_TO_TICKS(100));
            i += n;
        }
        if (init_result == ESP_OK) return ESP_OK;
        ESP_LOGW(TAG, "OLED init attempt %d failed (%s), resetting I2C bus",
                 attempt + 1, esp_err_to_name(init_result));
        i2c_master_bus_reset(handle);
        vTaskDelay(pdMS_TO_TICKS(80));
    }
    return init_result;
}

static bool oled_task_reinit_pending;

static void oled_task(void *arg)
{
    bool last_ble = false, last_wifi = false, drawn = false;
    encoder_view_t last_view = {0};
    int last_freqs[CHANNEL_COUNT] = {0};
    int last_amps[CHANNEL_COUNT] = {0};

    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        bool ble, wifi, valid;
        encoder_view_t view;
        int freqs[CHANNEL_COUNT];
        int amps[CHANNEL_COUNT];
        taskENTER_CRITICAL(&state_lock);
        ble = pending_state.ble;
        wifi = pending_state.wifi;
        view = pending_state.view;
        memcpy(freqs, pending_state.freqs, sizeof(freqs));
        memcpy(amps, pending_state.amps, sizeof(amps));
        valid = pending_state.valid;
        taskEXIT_CRITICAL(&state_lock);

        if (!valid) continue;
        if (drawn && state_equal(ble, wifi, view, freqs, amps,
                                 last_ble, last_wifi, last_view, last_freqs, last_amps)) {
            continue;
        }

        if (oled_task_reinit_pending && i2c_bus) {
            if (oled_send_init_sequence(i2c_bus) == ESP_OK) {
                oled_task_reinit_pending = false;
            }
        }
        if (render_and_flush(ble, wifi, view, freqs, amps)) {
            last_ble = ble;
            last_wifi = wifi;
            last_view = view;
            memcpy(last_freqs, freqs, sizeof(last_freqs));
            memcpy(last_amps, amps, sizeof(last_amps));
            drawn = true;
        } else {
            drawn = false;
            oled_task_reinit_pending = true;
            ESP_LOGW(TAG, "OLED transfer failed, resetting bus and backing off");
            if (i2c_bus) i2c_master_bus_reset(i2c_bus);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }
}

bool oled_test_init(void)
{
#if BOARD_OLED_PORT_J5
    const int scl_pins[] = {PIN_I2C_J5_A, PIN_I2C_J5_B};
    const int sda_pins[] = {PIN_I2C_J5_B, PIN_I2C_J5_A};
    const int order_count = 2;
    const char *port_name = "J5";
#else
    const int scl_pins[] = {PIN_I2C_SCL};
    const int sda_pins[] = {PIN_I2C_SDA};
    const int order_count = 1;
    const char *port_name = "J2/J8";
#endif
    static const uint8_t oled_addrs[] = {0x3C, 0x3D};
    i2c_master_bus_handle_t handle = NULL;
    int address = 0;

    // Wait for SSD1306 onboard LDO and RC power-on reset to settle on cold boot.
    vTaskDelay(pdMS_TO_TICKS(250));

    for (int wiring = 0; wiring < order_count && !address; wiring++) {
        i2c_master_bus_config_t bus = {
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .i2c_port = I2C_NUM_0,
            .scl_io_num = scl_pins[wiring],
            .sda_io_num = sda_pins[wiring],
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        esp_err_t result = i2c_new_master_bus(&bus, &handle);
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "I2C bus initialization failed: %s", esp_err_to_name(result));
            return false;
        }
        ESP_LOGI(TAG, "Scanning %s SCL=GPIO%d SDA=GPIO%d", port_name, scl_pins[wiring], sda_pins[wiring]);
        for (int probe_try = 0; probe_try < 6 && !address; ++probe_try) {
            i2c_master_bus_reset(handle);
            vTaskDelay(pdMS_TO_TICKS(20));
            for (size_t idx = 0; idx < sizeof(oled_addrs); idx++) {
                if (i2c_master_probe(handle, oled_addrs[idx], 50) == ESP_OK) {
                    ESP_LOGI(TAG, "OLED ACK at 0x%02X (try %d)", oled_addrs[idx], probe_try + 1);
                    address = oled_addrs[idx];
                    break;
                }
            }
            if (!address) vTaskDelay(pdMS_TO_TICKS(120));
        }
        if (!address) {
            i2c_del_master_bus(handle);
            handle = NULL;
        }
    }
    if (!address) {
        ESP_LOGW(TAG, "No SSD1306 OLED ACK on %s", port_name);
        return false;
    }

    i2c_device_config_t device = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 100000,
    };
    if (i2c_master_bus_add_device(handle, &device, &display) != ESP_OK) {
        i2c_del_master_bus(handle);
        return false;
    }

    esp_err_t init_result = oled_send_init_sequence(handle);
    if (init_result != ESP_OK) {
        ESP_LOGE(TAG, "OLED initialization failed: %s", esp_err_to_name(init_result));
        i2c_master_bus_rm_device(display);
        display = NULL;
        i2c_del_master_bus(handle);
        return false;
    }
    oled_task_reinit_pending = false;

    i2c_bus = handle;
    BaseType_t ok = xTaskCreatePinnedToCore(oled_task, "oled", 3072, NULL, 2, &oled_task_handle, 0);
    if (ok != pdPASS) {
        i2c_master_bus_rm_device(display);
        display = NULL;
        i2c_bus = NULL;
        i2c_del_master_bus(handle);
        return false;
    }
    ESP_LOGI(TAG, "OLED 128x64 ready on %s (0x%02X, 100 kHz)", port_name, address);
    return true;
}

void oled_test_update(bool ble, bool wifi, encoder_view_t view)
{
    if (!display || !oled_task_handle) return;
    int freqs[CHANNEL_COUNT];
    int amps[CHANNEL_COUNT];
    for (int i = 0; i < CHANNEL_COUNT; ++i) {
        freqs[i] = encoder_output_value(i, FREQUENCY);
        amps[i] = encoder_output_value(i, AMPLITUDE);
    }
    taskENTER_CRITICAL(&state_lock);
    bool changed = !pending_state.valid ||
                   !state_equal(ble, wifi, view, freqs, amps,
                                pending_state.ble, pending_state.wifi, pending_state.view,
                                pending_state.freqs, pending_state.amps);
    pending_state.ble = ble;
    pending_state.wifi = wifi;
    pending_state.view = view;
    memcpy(pending_state.freqs, freqs, sizeof(freqs));
    memcpy(pending_state.amps, amps, sizeof(amps));
    pending_state.valid = true;
    taskEXIT_CRITICAL(&state_lock);
    if (changed) {
        xTaskNotifyGive(oled_task_handle);
    }
}
