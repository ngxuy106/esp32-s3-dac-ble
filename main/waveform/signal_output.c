#include "signal_output.h"
#include "board_pins.h"
#include "encoder.h"

#include <math.h>
#include <stdatomic.h>
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_private/esp_clk.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hal/gpio_ll.h"
#include "hal/ledc_ll.h"
#include "hal/spi_ll.h"

#define SAMPLE_RATE_HZ 62500u
#define TIMER_HZ 10000000u
#define PWM_CARRIER_HZ (5 * SAMPLE_RATE_HZ)
// 22-bit phase leaves 10 bits in the packed atomic word for Q9 amplitude (0..512).
#define PHASE_BITS 22u
#define PHASE_RANGE (1u << PHASE_BITS)
#define PHASE_MASK (PHASE_RANGE - 1u)
#define SINE_TABLE_SIZE 256u
#define AMP_Q9_UNIT 512u

// Publish frequency step and Q9 amplitude together in a single aligned word.
static _Atomic uint32_t channel_control[CHANNEL_COUNT];
static uint32_t phase[CHANNEL_COUNT];
static int16_t sine_table[SINE_TABLE_SIZE];
static gptimer_handle_t output_timer;
static bool output_paused;

void signal_output_update(void)
{
    for (int channel = 0; channel < CHANNEL_COUNT; ++channel) {
        const uint32_t hz = encoder_output_value(channel, FREQUENCY);
        const uint32_t amplitude = encoder_output_value(channel, AMPLITUDE);
        const uint32_t step = ((uint64_t)hz * PHASE_RANGE + SAMPLE_RATE_HZ / 2) / SAMPLE_RATE_HZ;
        const uint32_t amp_q9 = (amplitude * AMP_Q9_UNIT + 50u) / 100u;
        const uint32_t control = (amp_q9 << PHASE_BITS) | (step & PHASE_MASK);
        atomic_store_explicit(&channel_control[channel], control, memory_order_relaxed);
    }
}

static inline __attribute__((always_inline)) int32_t next_sample(int channel)
{
    const uint32_t control = atomic_load_explicit(&channel_control[channel], memory_order_relaxed);
    const uint32_t next_phase = (phase[channel] + (control & PHASE_MASK)) & PHASE_MASK;
    phase[channel] = next_phase;
    const uint32_t idx = next_phase >> (PHASE_BITS - 8);
    const int32_t frac = (int32_t)((next_phase >> (PHASE_BITS - 16)) & 0xFFu);
    const int32_t s0 = sine_table[idx];
    const int32_t s1 = sine_table[(idx + 1u) & (SINE_TABLE_SIZE - 1u)];
    const int32_t interp = s0 + (((s1 - s0) * frac) >> 8);
    const int32_t amp_q9 = (int32_t)(control >> PHASE_BITS);
    // Keep dividend non-negative before arithmetic shift to stay free of runtime division.
    return (int32_t)(((uint32_t)(interp * amp_q9 + (2048 * (int32_t)AMP_Q9_UNIT) + 256)) >> 9) - 2048;
}

static inline __attribute__((always_inline)) uint16_t clamp_dac(int32_t sample)
{
    int32_t val = 2048 + sample;
    if (val < 0) return 0;
    if (val > 4095) return 4095;
    return (uint16_t)val;
}

static inline __attribute__((always_inline)) void dac_write(uint16_t frame)
{
    // SPI2 is reserved for this ISR. The peripheral sends the low byte of
    // data_buf first, with each byte transmitted most significant bit first.
    GPSPI2.data_buf[0] = ((uint32_t)(frame & 0xff) << 8) | (frame >> 8);
    spi_ll_clear_int_stat(&GPSPI2);
    gpio_ll_set_level(&GPIO, PIN_DAC_CS, 0);
    spi_ll_user_start(&GPSPI2);
    for (uint32_t guard = 0; guard < 1000u && !spi_ll_usr_is_done(&GPSPI2); ++guard) {
    }
    gpio_ll_set_level(&GPIO, PIN_DAC_CS, 1);
}

static inline __attribute__((always_inline)) void pwm_write(ledc_channel_t channel, int32_t sample)
{
    const uint32_t duty = (uint32_t)(sample * 127 + (128 * 2048) + 1024) >> 11;
    ledc_ll_set_duty_int_part(&LEDC, LEDC_LOW_SPEED_MODE, channel, duty);
    ledc_ll_set_duty_start(&LEDC, LEDC_LOW_SPEED_MODE, channel);
    ledc_ll_ls_channel_update(&LEDC, LEDC_LOW_SPEED_MODE, channel);
}

static bool IRAM_ATTR output_sample(gptimer_handle_t timer,
                                    const gptimer_alarm_event_data_t *event, void *context)
{
    const uint16_t dac_a = clamp_dac(next_sample(0));
    const uint16_t dac_b = clamp_dac(next_sample(1));
    gpio_ll_set_level(&GPIO, PIN_DAC_LDAC, 1);
    dac_write(0x3000 | dac_a); // Channel A, unity gain (2.048 V FS), active.
    dac_write(0xb000 | dac_b); // Channel B, unity gain (2.048 V FS), active.
    // Updating the PWM channels also allows the DAC's CS-to-LDAC setup time.
    pwm_write(LEDC_CHANNEL_0, next_sample(2));
    pwm_write(LEDC_CHANNEL_1, next_sample(3));
    // Latch both DAC outputs together and leave LDAC low until the next sample.
    gpio_ll_set_level(&GPIO, PIN_DAC_LDAC, 0);
    return false;
}

static void init_dac(void)
{
    const gpio_config_t pins = {
        .pin_bit_mask = (1ULL << PIN_DAC_CS) | (1ULL << PIN_DAC_LDAC),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_set_level(PIN_DAC_CS, 1));
    ESP_ERROR_CHECK(gpio_set_level(PIN_DAC_LDAC, 1));
    ESP_ERROR_CHECK(gpio_config(&pins));

    // Reserve SPI2 and route its pins with the driver. Transactions use the
    // peripheral FIFO directly to meet the sample deadline in interrupt context.
    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_DAC_SDI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_DAC_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .data4_io_num = -1,
        .data5_io_num = -1,
        .data6_io_num = -1,
        .data7_io_num = -1,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED));
    spi_ll_master_init(&GPSPI2);
    spi_ll_set_clk_source(&GPSPI2, SPI_CLK_SRC_APB);
    spi_ll_master_set_clock(&GPSPI2, esp_clk_apb_freq(), 10000000, 128);
    spi_ll_master_set_mode(&GPSPI2, 0);
    spi_ll_set_half_duplex(&GPSPI2, true);
    spi_ll_enable_mosi(&GPSPI2, true);
    spi_ll_set_mosi_bitlen(&GPSPI2, 16);
    spi_ll_apply_config(&GPSPI2);
}

static void init_pwm(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = PWM_CARRIER_HZ,
        .clk_cfg = LEDC_USE_APB_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));
    ledc_channel_config_t output = {
        .gpio_num = PIN_PWM_CH3,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 128,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&output));
    output.gpio_num = PIN_PWM_CH4;
    output.channel = LEDC_CHANNEL_1;
    ESP_ERROR_CHECK(ledc_channel_config(&output));
}

static void init_on_core1(void *arg)
{
    SemaphoreHandle_t done = (SemaphoreHandle_t)arg;
    init_dac();
    init_pwm();

    const gptimer_config_t config = {
        .clk_src = GPTIMER_CLK_SRC_APB,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = TIMER_HZ,
        .intr_priority = 3,
    };
    const gptimer_event_callbacks_t callbacks = {.on_alarm = output_sample};
    const gptimer_alarm_config_t alarm = {
        .alarm_count = TIMER_HZ / SAMPLE_RATE_HZ,
        .flags.auto_reload_on_alarm = true,
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&config, &output_timer));
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(output_timer, &callbacks, NULL));
    ESP_ERROR_CHECK(gptimer_set_alarm_action(output_timer, &alarm));
    ESP_ERROR_CHECK(gptimer_enable(output_timer));
    ESP_ERROR_CHECK(gptimer_start(output_timer));
    xSemaphoreGive(done);
    vTaskDelete(NULL);
}

void signal_output_init(void)
{
    for (unsigned i = 0; i < SINE_TABLE_SIZE; ++i) {
        sine_table[i] = lroundf(2047.0f * sinf(6.28318530718f * i / SINE_TABLE_SIZE));
    }
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    ESP_ERROR_CHECK(done ? ESP_OK : ESP_ERR_NO_MEM);
    // Pin GPTimer ISR allocation to Core 1 so Wi-Fi/BLE on Core 0 are never starved.
    BaseType_t ok = xTaskCreatePinnedToCore(init_on_core1, "sig_init", 3072, done, 5, NULL, 1);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    xSemaphoreTake(done, portMAX_DELAY);
    vSemaphoreDelete(done);
}

void signal_output_set_paused(bool paused)
{
    if (!output_timer || paused == output_paused) {
        return;
    }
    if (paused) {
        ESP_ERROR_CHECK(gptimer_stop(output_timer));
        output_paused = true;
    } else {
        ESP_ERROR_CHECK(gptimer_start(output_timer));
        output_paused = false;
    }
}
