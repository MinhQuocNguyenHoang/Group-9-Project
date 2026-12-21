/***************************************************************************//**
 * @file app_lcd.c
 * @brief Triển khai hiển thị LCD 128x128 bằng GLIB + DMD (từ spi.zip).
 *        Hiển thị 2-4 thông tin cảm biến, chu kỳ đọc cảm biến, chu kỳ BLE,
 *        chế độ lọc và cảnh báo ngưỡng nhiệt độ.
 ******************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>

#include "services/display/app_lcd.h"
#include "drivers/spi/spi_bus.h"
#include "middleware/glib_lcd/glib.h"
#include "middleware/glib_lcd/dmd.h"
#include "middleware/glib_lcd/lcd.h"
#include "middleware/filter/sensor_filter.h"
#include "sl_board_control.h"
#include "em_gpio.h"
#include "app_log.h"

static GLIB_Context_t s_glib_ctx;
static bool s_lcd_ready = false;

static void split_float_2dec(float val, int *int_part, int *dec_part)
{
  int scaled = (int)(val * 100.0f);
  *int_part = scaled / 100;
  *dec_part = abs(scaled % 100);
}

static void split_float_1dec(float val, int *int_part, int *dec_part)
{
  int scaled = (int)(val * 10.0f);
  *int_part = scaled / 10;
  *dec_part = abs(scaled % 10);
}

static void ensure_lcd_bus_ready(void)
{
  // Đảm bảo chân DISP_ENABLE / VCOM_ENABLE (PD04) luôn ở mức CAO (EFR32 điều khiển LCD)
  GPIO_PinModeSet(gpioPortD, 4, gpioModePushPull, 1);

  // Đảm bảo BMP280 (CSB = PD02, Active Low) được bỏ chọn trước khi LCD truyền SPI.
  // Không gọi lcd_refresh() để reset USART2 nữa vì cả LCD và BMP280 đã dùng chung SPI Mode 0.
  GPIO_PinModeSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN, gpioModePushPull, 1);
}

void app_lcd_init(void)
{
  // Bỏ chọn BMP280 (CSB = PD02 -> HIGH) trước khi LCD khởi tạo và truyền trên bus SPI USART2
  GPIO_PinModeSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN, gpioModePushPull, 1);

  // Bật cấp nguồn và quyền điều khiển màn hình Memory LCD trên Mainboard (PD04 = 1)
  GPIO_PinModeSet(gpioPortD, 4, gpioModePushPull, 1);
  sl_status_t b_sc = sl_board_enable_display();
  if (b_sc != SL_STATUS_OK) {
    app_log("[LCD] sl_board_enable_display warning: 0x%04lX\r\n", (unsigned long)b_sc);
  }

  EMSTATUS status = DMD_init(0);
  if (status != DMD_OK) {
    app_log("[LCD] DMD_init failed: 0x%04lX\r\n", (unsigned long)status);
    return;
  }

  status = GLIB_contextInit(&s_glib_ctx);
  if (status != GLIB_OK) {
    app_log("[LCD] GLIB_contextInit failed: 0x%04lX\r\n", (unsigned long)status);
    return;
  }

  s_glib_ctx.backgroundColor = White;
  s_glib_ctx.foregroundColor = Black;

  GLIB_clear(&s_glib_ctx);
  GLIB_setFont(&s_glib_ctx, (GLIB_Font_t *)&GLIB_FontNarrow6x8);

  // Lưu ý: Font 6x8 trên màn hình 128px hiển thị tối đa 20 ký tự/dòng
  GLIB_drawStringOnLine(&s_glib_ctx, "DO AN 2026 - CAU 1", 0, GLIB_ALIGN_CENTER, 0, 4, true);
  GLIB_drawStringOnLine(&s_glib_ctx, "AHT20(I2C)+BMP(SPI)", 2, GLIB_ALIGN_CENTER, 0, 4, true);
  GLIB_drawStringOnLine(&s_glib_ctx, "BLE + UART Config",  4, GLIB_ALIGN_CENTER, 0, 4, true);
  GLIB_drawStringOnLine(&s_glib_ctx, "Initializing...",    6, GLIB_ALIGN_CENTER, 0, 4, true);

  DMD_updateDisplay();
  s_lcd_ready = true;
  app_log("[LCD] Memory LCD-TFT 128x128 initialized OK.\r\n");
}

void app_lcd_update(const system_config_t *cfg,
                    const aht20_data_t *aht,
                    const bmp280_data_t *bmp,
                    uint32_t sample_count)
{
  if (!s_lcd_ready || (cfg == NULL)) {
    return;
  }

  char line[28];
  uint8_t row = 0;
  int v_int = 0, v_dec = 0;

  ensure_lcd_bus_ready();

  GLIB_clear(&s_glib_ctx);
  GLIB_setFont(&s_glib_ctx, (GLIB_Font_t *)&GLIB_FontNarrow6x8);

  // Dòng 0: Tên BLE & số thứ tự mẫu
  snprintf(line, sizeof(line), "%s #%lu", cfg->device_name, (unsigned long)sample_count);
  GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);
  GLIB_drawStringOnLine(&s_glib_ctx, "--------------------", row++, GLIB_ALIGN_LEFT, 2, 2, true);

  // Thông tin 1: Nhiệt độ AHT20 (I2C) - chỉ hiển thị khi đọc thật từ cảm biến
  if (cfg->sensor_mask & SENSOR_MASK_AHT_TEMP) {
    if ((aht != NULL) && aht->valid) {
      split_float_2dec(aht->temperature, &v_int, &v_dec);
      snprintf(line, sizeof(line), "T(I2C): %d.%02d C", v_int, v_dec);
    } else {
      snprintf(line, sizeof(line), "T(I2C): NO CONN");
    }
    GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  // Thông tin 2: Độ ẩm AHT20 (I2C)
  if (cfg->sensor_mask & SENSOR_MASK_AHT_HUM) {
    if ((aht != NULL) && aht->valid) {
      split_float_2dec(aht->humidity, &v_int, &v_dec);
      snprintf(line, sizeof(line), "H(I2C): %d.%02d %%", v_int, v_dec);
    } else {
      snprintf(line, sizeof(line), "H(I2C): NO CONN");
    }
    GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  // Thông tin 3: Áp suất BMP280 (SPI)
  if (cfg->sensor_mask & SENSOR_MASK_BMP_PRESS) {
    if ((bmp != NULL) && bmp->valid) {
      split_float_1dec(bmp->pressure_hpa, &v_int, &v_dec);
      snprintf(line, sizeof(line), "P(SPI): %d.%d hPa", v_int, v_dec);
    } else {
      snprintf(line, sizeof(line), "P(SPI): NO CONN");
    }
    GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  // Thông tin 4: Nhiệt độ BMP280 (SPI)
  if (cfg->sensor_mask & SENSOR_MASK_BMP_TEMP) {
    if ((bmp != NULL) && bmp->valid) {
      split_float_2dec(bmp->temperature, &v_int, &v_dec);
      snprintf(line, sizeof(line), "T(SPI): %d.%02d C", v_int, v_dec);
    } else {
      snprintf(line, sizeof(line), "T(SPI): NO CONN");
    }
    GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  GLIB_drawStringOnLine(&s_glib_ctx, "--------------------", row++, GLIB_ALIGN_LEFT, 2, 2, true);

  // Chu kỳ đọc cảm biến (Bắt buộc hiển thị theo đề Câu 1)
  snprintf(line, sizeof(line), "Sample : %lu ms", (unsigned long)cfg->sample_period_ms);
  GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);

  // Chu kỳ quảng bá BLE
  snprintf(line, sizeof(line), "BLE Adv: %lu ms", (unsigned long)cfg->ble_adv_interval_ms);
  GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);

  // Chế độ lọc dữ liệu
  snprintf(line, sizeof(line), "Filter : %s", sensor_filter_mode_name(cfg->filter_mode));
  GLIB_drawStringOnLine(&s_glib_ctx, line, row++, GLIB_ALIGN_LEFT, 2, 2, true);

  // Trạng thái cảnh báo vượt ngưỡng nhiệt độ (<= 19 ký tự để không tràn 128px)
  if ((aht != NULL) && aht->valid && (aht->temperature >= cfg->temp_alert_thresh)) {
    GLIB_drawStringOnLine(&s_glib_ctx, "! HIGH TEMP ALERT !", row++, GLIB_ALIGN_CENTER, 0, 2, true);
  } else {
    GLIB_drawStringOnLine(&s_glib_ctx, "Status : NORMAL", row++, GLIB_ALIGN_LEFT, 2, 2, true);
  }

  DMD_updateDisplay();
}
