/***************************************************************************//**
 * @file mesh_energy.h
 * @brief Calibrated Software Energy Consumption Profiler for EFR32MG21
 *        (BRD4180B @ 3.3V, 38.4 MHz HFXO, +10 dBm BLE Mesh Radio + AHT20).
 *
 * Tracks per-packet energy (uJ), average current (mA), average power (mW),
 * total energy (mJ), and radio TX energy savings vs uncompressed 19B baseline.
 ******************************************************************************/
#ifndef MESH_ENERGY_H_
#define MESH_ENERGY_H_

#include <stdint.h>
#include <stdbool.h>

typedef struct {
  uint32_t pkt_count;
  uint32_t total_segments;
  uint32_t total_wire_bytes;
  uint32_t start_time_ms;
  double   energy_cpu_uj;
  double   energy_sensor_uj;
  double   energy_tx_uj;
  double   energy_rx_uj;
  double   last_pkt_uj;
} mesh_energy_ctx_t;

typedef struct {
  float    avg_current_ma;
  float    avg_power_mw;
  uint16_t energy_per_pkt_uj;
  uint16_t total_energy_mj;
  float    tx_energy_saved_pct;
  float    avg_pkt_bytes;
} mesh_energy_summary_t;

void mesh_energy_init(mesh_energy_ctx_t *ctx, uint32_t now_ms);

/**************************************************************************//**
 * @brief Account for one complete sampling + processing + crypto + TX cycle.
 *
 * @param[in,out] ctx           Energy context.
 * @param[in]     now_ms        Current monotonic uptime (ms).
 * @param[in]     period_ms     Sampling period (ms).
 * @param[in]     cpu_us        Measured CPU active time (DSP + codec + crypto) in us.
 * @param[in]     wire_bytes    Over-the-air vendor payload length (bytes).
 * @param[in]     mesh_segments Number of BLE Mesh SAR segments (1 = unsegmented).
 * @param[in]     nettx_repeats Network layer transmissions per segment (nettx_cnt + 1).
 * @param[in]     relay_enabled True if node keeps Mesh RX scanner active for relaying.
 *****************************************************************************/
void mesh_energy_record_tx(mesh_energy_ctx_t *ctx,
                           uint32_t           now_ms,
                           uint32_t           period_ms,
                           uint32_t           cpu_us,
                           uint8_t            wire_bytes,
                           uint8_t            mesh_segments,
                           uint8_t            nettx_repeats,
                           bool               relay_enabled);

void mesh_energy_get_summary(const mesh_energy_ctx_t *ctx,
                             uint32_t                 now_ms,
                             mesh_energy_summary_t   *out);

#endif /* MESH_ENERGY_H_ */
