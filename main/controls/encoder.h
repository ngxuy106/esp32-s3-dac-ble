#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CHANNEL_COUNT 4
#define MIN_FREQUENCY_HZ 1
#define MAX_FREQUENCY_HZ 9999
#define FREQUENCY_STEP_HZ 1
#define DIGIT_COUNT 4
#define DIGIT_SAVE_INDEX DIGIT_COUNT
#define LONG_PRESS_MS 500

typedef enum { SELECT_CHANNEL, SELECT_PARAMETER, SELECT_DIGIT, EDIT_VALUE } encoder_screen_t;
typedef enum { FREQUENCY, AMPLITUDE } encoder_parameter_t;

typedef struct {
    encoder_screen_t screen;
    encoder_parameter_t parameter;
    int channel;
    int digit;
    int value;
    bool dirty;
    bool save_error;
} encoder_view_t;

int encoder_digit_weight(int digit);
int encoder_step_frequency(int current_hz, int digit, int delta);
void encoder_init(void);
void encoder_poll(void);
encoder_view_t encoder_view(void);
int encoder_output_value(int channel, encoder_parameter_t parameter);
bool encoder_set_channel(int channel, int frequency_hz, int amplitude_percent);
