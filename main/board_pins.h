#pragma once
// Verified directly from esp32_s3_Dac.kicad_pcb & esp32_s3_Dac.kicad_sch (KiCad 10)
#include "driver/gpio.h"

// --- Status LED & System Buttons ---
#define PIN_LED_STAT        GPIO_NUM_1   // Active HIGH (IO1 -> R23 2.2k -> D3 Green -> GND)
#define PIN_BTN_BOOT        GPIO_NUM_0   // Active LOW  (SW2 -> GND, R8 10k pull-up)

// --- MCP4822 Dual 12-bit SPI DAC (U4) ---
#define PIN_DAC_CS          GPIO_NUM_10  // Active LOW
#define PIN_DAC_SDI         GPIO_NUM_11  // SPI MOSI
#define PIN_DAC_SCK         GPIO_NUM_12  // SPI SCK (max 20 MHz)
#define PIN_DAC_LDAC        GPIO_NUM_13  // Active LOW (latch dual channels simultaneously)

// --- PWM Analog Outputs (2-stage passive RC LPF, coupled -3dB ~ 8.58 kHz) ---
#define PIN_PWM_CH3         GPIO_NUM_21  // -> J4.2 (/CH3_OUT)
#define PIN_PWM_CH4         GPIO_NUM_14  // -> J4.3 (/CH4_OUT)

// --- I2C OLED Routing ---
// Active bring-up uses expansion header J5 (IO7/IO16).
// Set BOARD_OLED_PORT_J5 to 0 when connecting OLED to native header J2 (SDA=IO8, SCL=IO9).
#define BOARD_OLED_PORT_J5  1
#define PIN_I2C_SDA         GPIO_NUM_8   // J2.4 & J8.5
#define PIN_I2C_SCL         GPIO_NUM_9   // J2.3 & J8.4
#define PIN_I2C_J5_A        GPIO_NUM_7   // J5.4 (test bring-up)
#define PIN_I2C_J5_B        GPIO_NUM_16  // J5.5 (test bring-up)

// --- EC11 Rotary Encoder (SW4, hardware 10k pull-up + 4.7nF RC debounce) ---
#define PIN_ENC_A           GPIO_NUM_4
#define PIN_ENC_B           GPIO_NUM_5
#define PIN_ENC_SW          GPIO_NUM_6   // Active LOW

// --- 4x4 Matrix Keypad Header (J7, pins 3..10) ---
#define PIN_KP1             GPIO_NUM_2
#define PIN_KP2             GPIO_NUM_42
#define PIN_KP3             GPIO_NUM_41
#define PIN_KP4             GPIO_NUM_40
#define PIN_KP5             GPIO_NUM_39
#define PIN_KP6             GPIO_NUM_38
#define PIN_KP7             GPIO_NUM_48
#define PIN_KP8             GPIO_NUM_47

// --- Spare GPIO Expansion Header (J5, pins 4..7) ---
#define PIN_EXP_IO7         GPIO_NUM_7
#define PIN_EXP_IO16        GPIO_NUM_16
#define PIN_EXP_IO17        GPIO_NUM_17
#define PIN_EXP_IO18        GPIO_NUM_18

// --- Native USB (Reserved - DO NOT reassign) ---
// GPIO19 = USB_D-, GPIO20 = USB_D+
