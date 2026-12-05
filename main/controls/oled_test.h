#pragma once
#include <stdbool.h>
#include "encoder.h"
bool oled_test_init(void);
void oled_test_update(bool ble, bool wifi, encoder_view_t view);


