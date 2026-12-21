/***************************************************************************//**
 * @file bmp280.h
 * @brief Sensor Device Layer - Driver cảm biến Áp suất & Nhiệt độ BMP280 (SPI).
 *        Chỉ phụ thuộc vào lớp trừu tượng drivers/spi/spi_bus.h.
 ******************************************************************************/
#ifndef SENSORS_BMP280_BMP280_H_
#define SENSORS_BMP280_BMP280_H_

#include <stdint.h>
#include <stdbool.h>
#include "sl_status.h"

#define BMP280_REG_CHIP_ID      0xD0
#define BMP280_REG_RESET        0xE0
#define BMP280_REG_STATUS       0xF3
#define BMP280_REG_CTRL_MEAS    0xF4
#define BMP280_REG_CONFIG       0xF5
#define BMP280_REG_PRESS_MSB    0xF7
#define BMP280_REG_CALIB_START  0x88

#define BMP280_CHIP_ID_VAL      0x58
#define BME280_CHIP_ID_VAL      0x60

typedef struct {
  float    temperature;     // Nhiệt độ BMP280 (°C)
  float    pressure_pa;     // Áp suất khí quyển (Pa)
  float    pressure_hpa;    // Áp suất khí quyển (hPa)
  float    altitude_m;      // Độ cao tương đối so với mực nước biển (m)
  uint16_t press_hpa_x10;   // Áp suất * 10 (ví dụ 10128 = 1012.8 hPa)
  int16_t  temp_x100;       // Nhiệt độ * 100
  uint8_t  chip_id;         // 0x58 (BMP280) hoặc 0x60 (BME280)
  bool     valid;           // true nếu đọc thành công từ phần cứng thật
} bmp280_data_t;

sl_status_t bmp280_init(void);
sl_status_t bmp280_read(bmp280_data_t *data);

#endif /* SENSORS_BMP280_BMP280_H_ */
