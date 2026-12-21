/***************************************************************************//**
 * @file bmp280.c
 * @brief Triển khai đọc cảm biến BMP280 (SPI 4-wire) thông qua HAL spi_bus.h.
 ******************************************************************************/
#include <stddef.h>
#include <math.h>
#include "sensors/bmp280/bmp280.h"
#include "drivers/spi/spi_bus.h"
#include "sl_sleeptimer.h"
#include "app_log.h"

typedef struct {
  uint16_t dig_T1;
  int16_t  dig_T2;
  int16_t  dig_T3;
  uint16_t dig_P1;
  int16_t  dig_P2;
  int16_t  dig_P3;
  int16_t  dig_P4;
  int16_t  dig_P5;
  int16_t  dig_P6;
  int16_t  dig_P7;
  int16_t  dig_P8;
  int16_t  dig_P9;
  int32_t  t_fine;
} bmp280_calib_t;

static bmp280_calib_t s_calib;
static bool s_bmp280_initialized = false;
static uint8_t s_chip_id = 0;

static void bmp280_write_reg(uint8_t reg_addr, uint8_t value)
{
  spi_bus_select_bmp280();
  // Trong SPI của BMP280: Bit 7 = 0 cho thao tác Write
  (void)spi_bus_transfer_byte((uint8_t)(reg_addr & 0x7FU));
  (void)spi_bus_transfer_byte(value);
  spi_bus_deselect_bmp280();
}

static void bmp280_read_regs(uint8_t reg_addr, uint8_t *rx_buf, uint16_t len)
{
  spi_bus_select_bmp280();
  // Trong SPI của BMP280: Bit 7 = 1 cho thao tác Read
  (void)spi_bus_transfer_byte((uint8_t)(reg_addr | 0x80U));
  for (uint16_t i = 0; i < len; i++) {
    rx_buf[i] = spi_bus_transfer_byte(0xFFU);
  }
  spi_bus_deselect_bmp280();
}

static void bmp280_load_calibration(void)
{
  uint8_t raw[24] = { 0 };
  bmp280_read_regs(BMP280_REG_CALIB_START, raw, sizeof(raw));

  s_calib.dig_T1 = (uint16_t)(((uint16_t)raw[1]  << 8) | raw[0]);
  s_calib.dig_T2 = (int16_t) (((uint16_t)raw[3]  << 8) | raw[2]);
  s_calib.dig_T3 = (int16_t) (((uint16_t)raw[5]  << 8) | raw[4]);
  s_calib.dig_P1 = (uint16_t)(((uint16_t)raw[7]  << 8) | raw[6]);
  s_calib.dig_P2 = (int16_t) (((uint16_t)raw[9]  << 8) | raw[8]);
  s_calib.dig_P3 = (int16_t) (((uint16_t)raw[11] << 8) | raw[10]);
  s_calib.dig_P4 = (int16_t) (((uint16_t)raw[13] << 8) | raw[12]);
  s_calib.dig_P5 = (int16_t) (((uint16_t)raw[15] << 8) | raw[14]);
  s_calib.dig_P6 = (int16_t) (((uint16_t)raw[17] << 8) | raw[16]);
  s_calib.dig_P7 = (int16_t) (((uint16_t)raw[19] << 8) | raw[18]);
  s_calib.dig_P8 = (int16_t) (((uint16_t)raw[21] << 8) | raw[20]);
  s_calib.dig_P9 = (int16_t) (((uint16_t)raw[23] << 8) | raw[22]);
}

sl_status_t bmp280_init(void)
{
  spi_bus_init();
  sl_sleeptimer_delay_millisecond(10);

  uint8_t chip_id = 0;
  bmp280_read_regs(BMP280_REG_CHIP_ID, &chip_id, 1);
  if ((chip_id != BMP280_CHIP_ID_VAL) && (chip_id != BME280_CHIP_ID_VAL)) {
    // Thử đọc lại 1 lần phòng trường hợp cạnh xuống CSB đầu tiên mới chuyển BMP280 từ I2C sang SPI
    sl_sleeptimer_delay_millisecond(2);
    bmp280_read_regs(BMP280_REG_CHIP_ID, &chip_id, 1);
  }

  if ((chip_id != BMP280_CHIP_ID_VAL) && (chip_id != BME280_CHIP_ID_VAL)) {
    app_log("[BMP280] Not detected on SPI USART2 (CHIP_ID=0x%02X)\r\n", chip_id);
    s_bmp280_initialized = false;
    return SL_STATUS_NOT_FOUND;
  }

  s_chip_id = chip_id;

  // 1. Soft Reset
  bmp280_write_reg(BMP280_REG_RESET, 0xB6U);
  sl_sleeptimer_delay_millisecond(10);

  // 2. Đọc 24 bytes hệ số hiệu chuẩn từ NVM (0x88..0x9F) và kiểm tra hợp lệ
  bmp280_load_calibration();
  if ((s_calib.dig_T1 == 0U) || (s_calib.dig_P1 == 0U)) {
    app_log("[BMP280] Invalid calibration (dig_T1=%u, dig_P1=%u)\r\n",
            (unsigned int)s_calib.dig_T1, (unsigned int)s_calib.dig_P1);
    s_bmp280_initialized = false;
    return SL_STATUS_FAIL;
  }

  // 3. CONFIG (0xF5): t_sb = 500ms (100), IIR filter = x4 (010), 4-wire SPI (0) -> 0x88
  bmp280_write_reg(BMP280_REG_CONFIG, (uint8_t)((4U << 5) | (2U << 2)));

  // 4. CTRL_MEAS (0xF4): osrs_t = x2 (010), osrs_p = x16 (101), Normal mode (11) -> 0x57
  bmp280_write_reg(BMP280_REG_CTRL_MEAS, (uint8_t)((2U << 5) | (5U << 2) | 3U));

  // Chờ hoàn tất phép đo đầu tiên (~43.2 ms max với osrs_t=x2, osrs_p=x16)
  sl_sleeptimer_delay_millisecond(50);

  s_bmp280_initialized = true;
  app_log("[BMP280] Initialized OK on SPI USART2 (CHIP_ID=0x%02X, T1=%u, P1=%u)\r\n",
          s_chip_id, (unsigned int)s_calib.dig_T1, (unsigned int)s_calib.dig_P1);
  return SL_STATUS_OK;
}

static int32_t bmp280_compensate_T(int32_t adc_T)
{
  int32_t var1, var2, T;
  var1 = ((((adc_T >> 3) - ((int32_t)s_calib.dig_T1 << 1))) * ((int32_t)s_calib.dig_T2)) >> 11;
  var2 = (((((adc_T >> 4) - ((int32_t)s_calib.dig_T1)) * ((adc_T >> 4) - ((int32_t)s_calib.dig_T1))) >> 12) *
          ((int32_t)s_calib.dig_T3)) >> 14;
  s_calib.t_fine = var1 + var2;
  T = (s_calib.t_fine * 5 + 128) >> 8;
  return T;
}

static uint32_t bmp280_compensate_P(int32_t adc_P)
{
  int64_t var1, var2, p;
  var1 = ((int64_t)s_calib.t_fine) - 128000;
  var2 = var1 * var1 * (int64_t)s_calib.dig_P6;
  var2 = var2 + ((var1 * (int64_t)s_calib.dig_P5) << 17);
  var2 = var2 + (((int64_t)s_calib.dig_P4) << 35);
  var1 = ((var1 * var1 * (int64_t)s_calib.dig_P3) >> 8) + ((var1 * (int64_t)s_calib.dig_P2) << 12);
  var1 = (((((int64_t)1) << 47) + var1)) * ((int64_t)s_calib.dig_P1) >> 33;
  if (var1 == 0) {
    return 0;
  }
  p = 1048576 - adc_P;
  p = (((p << 31) - var2) * 3125) / var1;
  var1 = (((int64_t)s_calib.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
  var2 = (((int64_t)s_calib.dig_P8) * p) >> 19;
  p = ((p + var1 + var2) >> 8) + (((int64_t)s_calib.dig_P7) << 4);
  if (p < 0) {
    return 0U;
  }
  return (uint32_t)(p >> 8); /* Pa (giống bt_soc_empty_4) */
}

sl_status_t bmp280_read(bmp280_data_t *data)
{
  if (data == NULL) {
    return SL_STATUS_NULL_POINTER;
  }

  if (!s_bmp280_initialized) {
    if (bmp280_init() != SL_STATUS_OK) {
      data->valid = false;
      return SL_STATUS_NOT_INITIALIZED;
    }
  }

  // Xác nhận cảm biến còn phản hồi đúng CHIP_ID trên bus SPI
  uint8_t chip_id = 0;
  bmp280_read_regs(BMP280_REG_CHIP_ID, &chip_id, 1);
  if ((chip_id != BMP280_CHIP_ID_VAL) && (chip_id != BME280_CHIP_ID_VAL)) {
    app_log("[BMP280] Lost connection on SPI USART2 (CHIP_ID=0x%02X)\r\n", chip_id);
    s_bmp280_initialized = false;
    data->valid = false;
    return SL_STATUS_NOT_FOUND;
  }

  uint8_t raw[6] = { 0 };
  bmp280_read_regs(BMP280_REG_PRESS_MSB, raw, sizeof(raw));

  int32_t adc_P = ((int32_t)raw[0] << 12) | ((int32_t)raw[1] << 4) | ((int32_t)(raw[2] >> 4));
  int32_t adc_T = ((int32_t)raw[3] << 12) | ((int32_t)raw[4] << 4) | ((int32_t)(raw[5] >> 4));

  if ((adc_P == 0x80000) || (adc_T == 0x80000)
      || (adc_P == 0) || (adc_T == 0)
      || (adc_P == 0xFFFFF) || (adc_T == 0xFFFFF)) {
    s_bmp280_initialized = false;
    data->valid = false;
    return SL_STATUS_FAIL;
  }

  int32_t  temp_x100 = bmp280_compensate_T(adc_T);
  uint32_t press_pa  = bmp280_compensate_P(adc_P);

  // Kiểm tra dải đo vật lý hợp lệ của BMP280 (300..1100 hPa = 30000..110000 Pa)
  if ((press_pa < 30000U) || (press_pa > 110000U)) {
    app_log("[BMP280] Out-of-range P=%lu Pa, T=%ld/100 (adc_P=0x%05lX, adc_T=0x%05lX, T1=%u, P1=%u)\r\n",
            (unsigned long)press_pa,
            (long)temp_x100,
            (unsigned long)adc_P,
            (unsigned long)adc_T,
            (unsigned int)s_calib.dig_T1,
            (unsigned int)s_calib.dig_P1);
    s_bmp280_initialized = false;
    data->valid = false;
    return SL_STATUS_FAIL;
  }

  data->temperature   = (float)temp_x100 / 100.0f;
  data->pressure_pa   = (float)press_pa;
  data->pressure_hpa  = (float)press_pa / 100.0f;
  data->altitude_m    = 44330.0f * (1.0f - powf(data->pressure_hpa / 1013.25f, 0.19029495f));
  data->temp_x100     = (int16_t)temp_x100;
  data->press_hpa_x10 = (uint16_t)(press_pa / 10U);
  data->chip_id       = s_chip_id;
  data->valid         = true;

  return SL_STATUS_OK;
}
