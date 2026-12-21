/***************************************************************************//**
 * @file mesh_dsp.c
 * @brief Implementation of 4 DSP filters + physical validation & spike rejection
 *        for AHT20 sensor readings on btmesh_client.
 ******************************************************************************/
#include <string.h>
#include <math.h>
#include "mesh_dsp.h"

#define DSP_WINDOW_SIZE         5U
#define DSP_TEMP_MIN_C         (-40.0f)
#define DSP_TEMP_MAX_C          85.0f
#define DSP_HUM_MIN_PCT         0.0f
#define DSP_HUM_MAX_PCT         100.0f
#define DSP_MAX_TEMP_JUMP_C     15.0f   // Reject single-sample I2C glitch > 15 C

static float   s_hist_t[DSP_WINDOW_SIZE];
static float   s_hist_h[DSP_WINDOW_SIZE];
static uint8_t s_count = 0U;
static uint8_t s_idx   = 0U;
static bool    s_ema_init = false;
static float   s_ema_t = 0.0f;
static float   s_ema_h = 0.0f;
static bool    s_has_prev = false;
static float   s_prev_t = 0.0f;
static uint8_t s_spike_streak = 0U;

static float median3(float a, float b, float c)
{
  if ((a <= b && b <= c) || (c <= b && b <= a)) return b;
  if ((b <= a && a <= c) || (c <= a && a <= b)) return a;
  return c;
}

void mesh_dsp_reset(void)
{
  memset(s_hist_t, 0, sizeof(s_hist_t));
  memset(s_hist_h, 0, sizeof(s_hist_h));
  s_count        = 0U;
  s_idx          = 0U;
  s_ema_init     = false;
  s_has_prev     = false;
  s_spike_streak = 0U;
}

void mesh_dsp_apply(uint8_t                    mode,
                    const mesh_aht20_sample_t *raw_in,
                    mesh_aht20_sample_t       *filtered_out)
{
  const float alpha = 0.30f;

  if ((raw_in == NULL) || (filtered_out == NULL)) {
    return;
  }

  *filtered_out = *raw_in;
  if (!raw_in->valid) {
    return;
  }

  // 1. Physical range sanity validation (AHT20 operating envelope)
  if ((raw_in->temperature < DSP_TEMP_MIN_C) || (raw_in->temperature > DSP_TEMP_MAX_C)
      || (raw_in->humidity < DSP_HUM_MIN_PCT) || (raw_in->humidity > DSP_HUM_MAX_PCT)) {
    filtered_out->valid = false;
    return;
  }

  // 2. Single-sample glitch / spike rejection (accept if sustained for 2 samples)
  float cur_t = raw_in->temperature;
  float cur_h = raw_in->humidity;
  if (s_has_prev && (fabsf(cur_t - s_prev_t) > DSP_MAX_TEMP_JUMP_C)) {
    s_spike_streak++;
    if (s_spike_streak < 2U) {
      cur_t = s_prev_t; // Clamp isolated glitch
    } else {
      s_spike_streak = 0U;
      s_prev_t = cur_t;
    }
  } else {
    s_spike_streak = 0U;
    s_prev_t = cur_t;
    s_has_prev = true;
  }

  // 3. Push into circular filter history
  s_hist_t[s_idx] = cur_t;
  s_hist_h[s_idx] = cur_h;
  s_idx = (uint8_t)((s_idx + 1U) % DSP_WINDOW_SIZE);
  if (s_count < DSP_WINDOW_SIZE) {
    s_count++;
  }

  // Update EMA state continuously for smooth hot-switching
  if (!s_ema_init) {
    s_ema_t    = cur_t;
    s_ema_h    = cur_h;
    s_ema_init = true;
  } else {
    s_ema_t = alpha * cur_t + (1.0f - alpha) * s_ema_t;
    s_ema_h = alpha * cur_h + (1.0f - alpha) * s_ema_h;
  }

  // 4. Select output by configured DSP mode
  if (mode == MESH_FILTER_RAW) {
    filtered_out->temperature = cur_t;
    filtered_out->humidity    = cur_h;
  } else if ((mode == MESH_FILTER_MOVING_AVG) && (s_count > 1U)) {
    float st = 0.0f, sh = 0.0f;
    for (uint8_t i = 0; i < s_count; i++) {
      st += s_hist_t[i];
      sh += s_hist_h[i];
    }
    filtered_out->temperature = st / (float)s_count;
    filtered_out->humidity    = sh / (float)s_count;
  } else if (mode == MESH_FILTER_EMA) {
    filtered_out->temperature = s_ema_t;
    filtered_out->humidity    = s_ema_h;
  } else if ((mode == MESH_FILTER_MEDIAN) && (s_count >= 3U)) {
    uint8_t i0 = (uint8_t)((s_idx + DSP_WINDOW_SIZE - 1U) % DSP_WINDOW_SIZE);
    uint8_t i1 = (uint8_t)((s_idx + DSP_WINDOW_SIZE - 2U) % DSP_WINDOW_SIZE);
    uint8_t i2 = (uint8_t)((s_idx + DSP_WINDOW_SIZE - 3U) % DSP_WINDOW_SIZE);
    filtered_out->temperature = median3(s_hist_t[i0], s_hist_t[i1], s_hist_t[i2]);
    filtered_out->humidity    = median3(s_hist_h[i0], s_hist_h[i1], s_hist_h[i2]);
  } else {
    filtered_out->temperature = cur_t;
    filtered_out->humidity    = cur_h;
  }

  filtered_out->temp_x100 = (int16_t)(filtered_out->temperature * 100.0f);
  filtered_out->hum_x100  = (uint16_t)(filtered_out->humidity * 100.0f);
  filtered_out->valid     = true;
}

const char *mesh_dsp_mode_name(uint8_t mode)
{
  switch (mode) {
    case MESH_FILTER_RAW:        return "RAW";
    case MESH_FILTER_MOVING_AVG: return "MovAvg(5)";
    case MESH_FILTER_EMA:        return "EMA(0.3)";
    case MESH_FILTER_MEDIAN:     return "Median(3)";
    default:                     return "RAW";
  }
}
