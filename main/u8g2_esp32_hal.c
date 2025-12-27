#include "u8g2_esp32_hal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static u8g2_esp32_hal_t u8g2_hal;

void u8g2_esp32_hal_init(u8g2_esp32_hal_t *hal)
{
    u8g2_hal = *hal;

    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = hal->sda,
        .scl_io_num = hal->scl,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 400000
    };

    i2c_param_config(hal->i2c_port, &conf);
    i2c_driver_install(hal->i2c_port, conf.mode, 0, 0, 0);
}

uint8_t u8g2_esp32_delay_cb(u8x8_t *u8x8,
                            uint8_t msg,
                            uint8_t arg_int,
                            void *arg_ptr)
{
    switch (msg) {
    case U8X8_MSG_DELAY_MILLI:
        vTaskDelay(pdMS_TO_TICKS(arg_int));
        break;
    case U8X8_MSG_DELAY_10MICRO:
        esp_rom_delay_us(10);
        break;
    case U8X8_MSG_DELAY_100NANO:
        __asm__ __volatile__("nop");
        break;
    }
    return 0;
}

uint8_t u8g2_esp32_i2c_cb(u8x8_t *u8x8,
                          uint8_t msg,
                          uint8_t arg_int,
                          void *arg_ptr)
{
    static i2c_cmd_handle_t cmd;

    switch (msg) {
    case U8X8_MSG_BYTE_INIT:
        break;

    case U8X8_MSG_BYTE_START_TRANSFER:
        cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (u8x8_GetI2CAddress(u8x8)), true);
        break;

    case U8X8_MSG_BYTE_SEND:
        i2c_master_write(cmd, (uint8_t *)arg_ptr, arg_int, true);
        break;

    case U8X8_MSG_BYTE_END_TRANSFER:
        i2c_master_stop(cmd);
        i2c_master_cmd_begin(u8g2_hal.i2c_port, cmd, pdMS_TO_TICKS(100));
        i2c_cmd_link_delete(cmd);
        break;
    }
    return 0;
}