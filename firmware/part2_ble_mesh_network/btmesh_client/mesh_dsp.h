/***************************************************************************//**
 * @file mesh_dsp.h
 * @brief Data Processing & Digital Signal Filtering for AHT20 on BLE Mesh Client.
 *        - Physical range sanity check (-40..85 C, 0..100 %RH)
 *        - Single-sample glitch / spike rejection
 *        - 4 selectable DSP filters (RAW, Moving Average N=5, EMA alpha=0.30, Median N=3)
 ******************************************************************************/
#ifndef MESH_DSP_H_
#define MESH_DSP_H_

#include <stdint.h>
#include <stdbool.h>
#include "my_model_def.h"

typedef struct {
  float    temperature;
  float    humidity;
  int16_t  temp_x100;
  uint16_t hum_x100;
  bool     valid;
} mesh_aht20_sample_t;

void mesh_dsp_reset(void);

void mesh_dsp_apply(uint8_t                    mode,
                    const mesh_aht20_sample_t *raw_in,
                    mesh_aht20_sample_t       *filtered_out);

const char *mesh_dsp_mode_name(uint8_t mode);

#endif /* MESH_DSP_H_ */
