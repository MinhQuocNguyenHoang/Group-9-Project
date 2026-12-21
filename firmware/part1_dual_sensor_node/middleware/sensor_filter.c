/***************************************************************************//**
 * @file sensor_filter.c
 * @brief Triển khai 4 thuật toán lọc số độc lập cho từng cảm biến:
 *        chỉ cập nhật bộ đệm lọc khi cảm biến tương ứng có valid == true
 *        (không trộn giá trị 0 khi chưa nối cảm biến).
 ******************************************************************************/
#include <stdbool.h>
#include <string.h>
#include "middleware/filter/sensor_filter.h"

#define FILTER_WINDOW_SIZE      5

// Bộ đệm lọc riêng cho cảm biến 1: AHT20 (I2C)
static float   s_hist_aht_t[FILTER_WINDOW_SIZE];
static float   s_hist_aht_h[FILTER_WINDOW_SIZE];
static uint8_t s_aht_count = 0;
static uint8_t s_aht_idx   = 0;
static bool    s_aht_ema_init = false;
static float   s_ema_aht_t = 0.0f;
static float   s_ema_aht_h = 0.0f;

// Bộ đệm lọc riêng cho cảm biến 2: BMP280 (SPI)
static float   s_hist_bmp_p[FILTER_WINDOW_SIZE];
static float   s_hist_bmp_t[FILTER_WINDOW_SIZE];
static uint8_t s_bmp_count = 0;
static uint8_t s_bmp_idx   = 0;
static bool    s_bmp_ema_init = false;
static float   s_ema_bmp_p = 0.0f;
static float   s_ema_bmp_t = 0.0f;

static float median3(float a, float b, float c)
{
  if ((a <= b && b <= c) || (c <= b && b <= a)) return b;
  if ((b <= a && a <= c) || (c <= a && a <= b)) return a;
  return c;
}

void sensor_filter_reset(void)
{
  memset(s_hist_aht_t, 0, sizeof(s_hist_aht_t));
  memset(s_hist_aht_h, 0, sizeof(s_hist_aht_h));
  memset(s_hist_bmp_p, 0, sizeof(s_hist_bmp_p));
  memset(s_hist_bmp_t, 0, sizeof(s_hist_bmp_t));
  s_aht_count    = 0;
  s_aht_idx      = 0;
  s_aht_ema_init = false;
  s_bmp_count    = 0;
  s_bmp_idx      = 0;
  s_bmp_ema_init = false;
}

void sensor_filter_apply(uint8_t mode,
                         const aht20_data_t *aht_raw,
                         const bmp280_data_t *bmp_raw,
                         aht20_data_t *aht_out,
                         bmp280_data_t *bmp_out)
{
  const float alpha = 0.30f;

  // --- 1. Lọc độc lập cho AHT20 (I2C) nếu valid == true ---
  *aht_out = *aht_raw;
  if (aht_raw->valid) {
    s_hist_aht_t[s_aht_idx] = aht_raw->temperature;
    s_hist_aht_h[s_aht_idx] = aht_raw->humidity;
    s_aht_idx = (uint8_t)((s_aht_idx + 1U) % FILTER_WINDOW_SIZE);
    if (s_aht_count < FILTER_WINDOW_SIZE) s_aht_count++;

    if (!s_aht_ema_init) {
      s_ema_aht_t = aht_raw->temperature;
      s_ema_aht_h = aht_raw->humidity;
      s_aht_ema_init = true;
    } else {
      s_ema_aht_t = alpha * aht_raw->temperature + (1.0f - alpha) * s_ema_aht_t;
      s_ema_aht_h = alpha * aht_raw->humidity    + (1.0f - alpha) * s_ema_aht_h;
    }

    if ((mode == FILTER_MODE_MOVING_AVG) && (s_aht_count > 1U)) {
      float st = 0.0f, sh = 0.0f;
      for (uint8_t i = 0; i < s_aht_count; i++) {
        st += s_hist_aht_t[i];
        sh += s_hist_aht_h[i];
      }
      aht_out->temperature = st / (float)s_aht_count;
      aht_out->humidity    = sh / (float)s_aht_count;
    } else if (mode == FILTER_MODE_EMA) {
      aht_out->temperature = s_ema_aht_t;
      aht_out->humidity    = s_ema_aht_h;
    } else if ((mode == FILTER_MODE_MEDIAN) && (s_aht_count >= 3U)) {
      uint8_t i0 = (uint8_t)((s_aht_idx + FILTER_WINDOW_SIZE - 1U) % FILTER_WINDOW_SIZE);
      uint8_t i1 = (uint8_t)((s_aht_idx + FILTER_WINDOW_SIZE - 2U) % FILTER_WINDOW_SIZE);
      uint8_t i2 = (uint8_t)((s_aht_idx + FILTER_WINDOW_SIZE - 3U) % FILTER_WINDOW_SIZE);
      aht_out->temperature = median3(s_hist_aht_t[i0], s_hist_aht_t[i1], s_hist_aht_t[i2]);
      aht_out->humidity    = median3(s_hist_aht_h[i0], s_hist_aht_h[i1], s_hist_aht_h[i2]);
    }

    aht_out->temp_x100 = (int16_t)(aht_out->temperature * 100.0f);
    aht_out->hum_x100  = (uint16_t)(aht_out->humidity * 100.0f);
  }

  // --- 2. Lọc độc lập cho BMP280 (SPI) nếu valid == true ---
  *bmp_out = *bmp_raw;
  if (bmp_raw->valid) {
    s_hist_bmp_p[s_bmp_idx] = bmp_raw->pressure_hpa;
    s_hist_bmp_t[s_bmp_idx] = bmp_raw->temperature;
    s_bmp_idx = (uint8_t)((s_bmp_idx + 1U) % FILTER_WINDOW_SIZE);
    if (s_bmp_count < FILTER_WINDOW_SIZE) s_bmp_count++;

    if (!s_bmp_ema_init) {
      s_ema_bmp_p = bmp_raw->pressure_hpa;
      s_ema_bmp_t = bmp_raw->temperature;
      s_bmp_ema_init = true;
    } else {
      s_ema_bmp_p = alpha * bmp_raw->pressure_hpa + (1.0f - alpha) * s_ema_bmp_p;
      s_ema_bmp_t = alpha * bmp_raw->temperature  + (1.0f - alpha) * s_ema_bmp_t;
    }

    if ((mode == FILTER_MODE_MOVING_AVG) && (s_bmp_count > 1U)) {
      float sp = 0.0f, st = 0.0f;
      for (uint8_t i = 0; i < s_bmp_count; i++) {
        sp += s_hist_bmp_p[i];
        st += s_hist_bmp_t[i];
      }
      bmp_out->pressure_hpa = sp / (float)s_bmp_count;
      bmp_out->temperature  = st / (float)s_bmp_count;
    } else if (mode == FILTER_MODE_EMA) {
      bmp_out->pressure_hpa = s_ema_bmp_p;
      bmp_out->temperature  = s_ema_bmp_t;
    } else if ((mode == FILTER_MODE_MEDIAN) && (s_bmp_count >= 3U)) {
      uint8_t i0 = (uint8_t)((s_bmp_idx + FILTER_WINDOW_SIZE - 1U) % FILTER_WINDOW_SIZE);
      uint8_t i1 = (uint8_t)((s_bmp_idx + FILTER_WINDOW_SIZE - 2U) % FILTER_WINDOW_SIZE);
      uint8_t i2 = (uint8_t)((s_bmp_idx + FILTER_WINDOW_SIZE - 3U) % FILTER_WINDOW_SIZE);
      bmp_out->pressure_hpa = median3(s_hist_bmp_p[i0], s_hist_bmp_p[i1], s_hist_bmp_p[i2]);
      bmp_out->temperature  = median3(s_hist_bmp_t[i0], s_hist_bmp_t[i1], s_hist_bmp_t[i2]);
    }

    bmp_out->press_hpa_x10 = (uint16_t)(bmp_out->pressure_hpa * 10.0f);
    bmp_out->temp_x100     = (int16_t)(bmp_out->temperature * 100.0f);
  }
}

const char *sensor_filter_mode_name(uint8_t mode)
{
  switch (mode) {
    case FILTER_MODE_RAW:        return "RAW";
    case FILTER_MODE_MOVING_AVG: return "MovAvg(5)";
    case FILTER_MODE_EMA:        return "EMA(0.3)";
    case FILTER_MODE_MEDIAN:     return "Median(3)";
    default:                     return "RAW";
  }
}
