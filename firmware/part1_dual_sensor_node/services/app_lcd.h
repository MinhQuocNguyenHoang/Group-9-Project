/***************************************************************************//**
 * @file app_lcd.h
 * @brief Display Service - Hiển thị dữ liệu cảm biến AHT20 (I2C), BMP280 (SPI)
 *        và chu kỳ đo/BLE lên màn hình Memory LCD-TFT 128x128 (sử dụng bộ
 *        thư viện GLIB + DMD từ spi.zip).
 ******************************************************************************/
#ifndef SERVICES_DISPLAY_APP_LCD_H_
#define SERVICES_DISPLAY_APP_LCD_H_

#include <stdint.h>
#include "app.h"
#include "sensors/aht20/aht20.h"
#include "sensors/bmp280/bmp280.h"

void app_lcd_init(void);

void app_lcd_update(const system_config_t *cfg,
                    const aht20_data_t *aht,
                    const bmp280_data_t *bmp,
                    uint32_t sample_count);

#endif /* SERVICES_DISPLAY_APP_LCD_H_ */
