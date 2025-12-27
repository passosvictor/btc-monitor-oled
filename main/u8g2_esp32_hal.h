#pragma once

#include "u8g2.h"
#include "driver/i2c.h"
#include "driver/gpio.h"

typedef struct {
    i2c_port_t i2c_port;
    gpio_num_t sda;
    gpio_num_t scl;
    gpio_num_t reset;
} u8g2_esp32_hal_t;

void u8g2_esp32_hal_init(u8g2_esp32_hal_t *hal);

uint8_t u8g2_esp32_i2c_cb(u8x8_t *u8x8,
                          uint8_t msg,
                          uint8_t arg_int,
                          void *arg_ptr);

uint8_t u8g2_esp32_delay_cb(u8x8_t *u8x8,
                            uint8_t msg,
                            uint8_t arg_int,
                            void *arg_ptr);