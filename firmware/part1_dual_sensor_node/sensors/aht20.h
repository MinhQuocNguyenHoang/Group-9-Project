/***************************************************************************//**
 * @file aht20.h
 * @brief Sensor Device Layer - Driver cảm biến Nhiệt độ & Độ ẩm AHT20 (I2C).
 *        Chỉ phụ thuộc vào lớp trừu tượng drivers/i2c/i2c_bus.h.
 ******************************************************************************/
#ifndef SENSORS_AHT20_AHT20_H_
#define SENSORS_AHT20_AHT20_H_

#include <stdint.h>
#include <stdbool.h>
#include "sl_status.h"

#define AHT20_I2C_ADDR          0x38

#define AHT20_CMD_INIT          0xBE
#define AHT20_CMD_TRIGGER       0xAC
#define AHT20_CMD_SOFTRESET     0xBA
#define AHT20_CMD_STATUS        0x71

typedef struct {
  float    temperature;     // Nhiệt độ (°C)
  float    humidity;        // Độ ẩm tương đối (%RH)
  int16_t  temp_x100;       // Nhiệt độ * 100 (ví dụ 2850 = 28.50 °C)
  uint16_t hum_x100;        // Độ ẩm * 100 (ví dụ 6520 = 65.20 %RH)
  bool     valid;           // true nếu đọc thành công từ phần cứng thật
} aht20_data_t;

sl_status_t aht20_init(void);
sl_status_t aht20_soft_reset(void);
sl_status_t aht20_trigger(void);
sl_status_t aht20_fetch(aht20_data_t *data);
sl_status_t aht20_read(aht20_data_t *data);

#endif /* SENSORS_AHT20_AHT20_H_ */
