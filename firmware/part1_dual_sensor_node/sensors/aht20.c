/***************************************************************************//**
 * @file aht20.c
 * @brief Triển khai đọc cảm biến AHT20 thông qua HAL drivers/i2c/i2c_bus.h.
 *        Hỗ trợ tự động khởi tạo lại nếu cảm biến được cắm vào sau khi boot.
 ******************************************************************************/
#include <stddef.h>
#include "sensors/aht20/aht20.h"
#include "drivers/i2c/i2c_bus.h"
#include "sl_sleeptimer.h"
#include "app_log.h"

static bool s_aht20_initialized = false;

static uint8_t aht20_crc8(const uint8_t *data, uint8_t len)
{
  uint8_t crc = 0xFFU;
  for (uint8_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (uint8_t bit = 8; bit > 0; --bit) {
      if (crc & 0x80U) {
        crc = (uint8_t)((crc << 1) ^ 0x31U);
      } else {
        crc = (uint8_t)(crc << 1);
      }
    }
  }
  return crc;
}

sl_status_t aht20_soft_reset(void)
{
  uint8_t cmd = AHT20_CMD_SOFTRESET;
  if (i2c_write(AHT20_I2C_ADDR, &cmd, 1) != i2cTransferDone) {
    s_aht20_initialized = false;
    return SL_STATUS_TRANSMIT;
  }
  sl_sleeptimer_delay_millisecond(20);
  return SL_STATUS_OK;
}

sl_status_t aht20_init(void)
{
  uint8_t cmd_status = AHT20_CMD_STATUS;
  uint8_t status_byte = 0;

  i2c_bus_init();
  sl_sleeptimer_delay_millisecond(40); // chờ cảm biến ổn định sau khi cấp nguồn

  if (i2c_write(AHT20_I2C_ADDR, &cmd_status, 1) != i2cTransferDone) {
    s_aht20_initialized = false;
    app_log("[AHT20] Not detected on I2C0 (addr 0x38)\r\n");
    return SL_STATUS_NOT_FOUND; // NACK: không có cảm biến trên bus
  }

  if (i2c_read(AHT20_I2C_ADDR, &status_byte, 1) != i2cTransferDone) {
    s_aht20_initialized = false;
    app_log("[AHT20] Failed to read status register\r\n");
    return SL_STATUS_RECEIVE;
  }

  // Nếu Bit[3] (CAL Enable) == 0 -> gửi lệnh khởi tạo/hiệu chuẩn
  if ((status_byte & 0x08U) == 0U) {
    const uint8_t init_cmd[3] = { AHT20_CMD_INIT, 0x08U, 0x00U };
    if (i2c_write(AHT20_I2C_ADDR, init_cmd, sizeof(init_cmd)) != i2cTransferDone) {
      s_aht20_initialized = false;
      return SL_STATUS_TRANSMIT;
    }
    sl_sleeptimer_delay_millisecond(10);
  }

  s_aht20_initialized = true;
  app_log("[AHT20] Initialized OK on I2C0 (status=0x%02X)\r\n", status_byte);
  return SL_STATUS_OK;
}

sl_status_t aht20_trigger(void)
{
  if (!s_aht20_initialized) {
    if (aht20_init() != SL_STATUS_OK) {
      return SL_STATUS_NOT_INITIALIZED;
    }
  }

  // Kích hoạt quá trình đo lường: 0xAC, 0x33, 0x00 (không block CPU)
  const uint8_t trigger_cmd[3] = { AHT20_CMD_TRIGGER, 0x33U, 0x00U };
  if (i2c_write(AHT20_I2C_ADDR, trigger_cmd, sizeof(trigger_cmd)) != i2cTransferDone) {
    s_aht20_initialized = false;
    return SL_STATUS_TRANSMIT;
  }

  return SL_STATUS_OK;
}

sl_status_t aht20_fetch(aht20_data_t *data)
{
  if (data == NULL) {
    return SL_STATUS_NULL_POINTER;
  }

  // Đọc 7 bytes dữ liệu đo + CRC-8 sau khi cảm biến hoàn tất chuyển đổi ADC (~80ms)
  uint8_t rx_buf[7] = { 0 };
  uint8_t retry = 5;
  while (retry > 0U) {
    if (i2c_read(AHT20_I2C_ADDR, rx_buf, sizeof(rx_buf)) != i2cTransferDone) {
      s_aht20_initialized = false;
      data->valid = false;
      return SL_STATUS_RECEIVE;
    }
    if ((rx_buf[0] & 0x80U) == 0U) {
      break; // Busy bit == 0 -> Dữ liệu sẵn sàng
    }
    sl_sleeptimer_delay_millisecond(5);
    retry--;
  }

  if (retry == 0U) {
    data->valid = false;
    return SL_STATUS_BUSY;
  }

  // Kiểm tra toàn vẹn dữ liệu bằng CRC-8 (đa thức 0x31, loại bỏ mẫu lỗi)
  uint8_t calc_crc = aht20_crc8(rx_buf, 6);
  if ((rx_buf[6] != 0x00U) && (rx_buf[6] != 0xFFU) && (calc_crc != rx_buf[6])) {
    app_log("[AHT20] CRC mismatch (calc=0x%02X, recv=0x%02X) -> sample rejected\r\n",
            calc_crc, rx_buf[6]);
    data->valid = false;
    return SL_STATUS_FAIL;
  }

  // Tách 20-bit Độ ẩm & 20-bit Nhiệt độ theo Datasheet AHT20
  uint32_t raw_hum = ((uint32_t)rx_buf[1] << 12)
                   | ((uint32_t)rx_buf[2] << 4)
                   | ((uint32_t)(rx_buf[3] >> 4) & 0x0FUL);

  uint32_t raw_temp = (((uint32_t)rx_buf[3] & 0x0FUL) << 16)
                    | ((uint32_t)rx_buf[4] << 8)
                    | ((uint32_t)rx_buf[5]);

  data->humidity    = ((float)raw_hum * 100.0f) / 1048576.0f;
  data->temperature = ((float)raw_temp * 200.0f) / 1048576.0f - 50.0f;

  if (data->humidity > 100.0f) data->humidity = 100.0f;
  if (data->humidity < 0.0f)   data->humidity = 0.0f;

  data->temp_x100 = (int16_t)(data->temperature * 100.0f);
  data->hum_x100  = (uint16_t)(data->humidity * 100.0f);
  data->valid     = true;

  return SL_STATUS_OK;
}

sl_status_t aht20_read(aht20_data_t *data)
{
  if (data == NULL) {
    return SL_STATUS_NULL_POINTER;
  }

  sl_status_t sc = aht20_trigger();
  if (sc != SL_STATUS_OK) {
    data->valid = false;
    return sc;
  }

  // Chờ chuyển đổi ADC bên trong AHT20 (~80ms)
  sl_sleeptimer_delay_millisecond(80);
  return aht20_fetch(data);
}
