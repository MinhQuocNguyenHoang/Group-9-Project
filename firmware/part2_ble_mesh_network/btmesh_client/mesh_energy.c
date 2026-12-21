/***************************************************************************//**
 * @file mesh_energy.c
 * @brief EFR32MG21A020F1024IM32 (BRD4180B) + AHT20 Calibrated Energy Model.
 *
 * Datasheet reference values (VDD = 3.3V):
 *   - EFR32MG21 EM0 CPU Active (38.4 MHz HFXO) :  3.80 mA -> 12.54 mW
 *   - EFR32MG21 Radio TX (+10 dBm, 1M PHY)     : 18.50 mA -> 61.05 mW
 *   - EFR32MG21 Radio RX (BLE 1M PHY)          :  8.80 mA -> 29.04 mW
 *   - EFR32MG21 EM2 Deep Sleep                 :  0.0045 mA -> 0.015 mW
 *   - AHT20 Active Measurement (~80 ms)        :  0.98 mA ->  3.23 mW
 ******************************************************************************/
#include <string.h>
#include "mesh_energy.h"

#define VDD_VOLTS                   3.30f
#define I_CPU_ACTIVE_MA             3.80f
#define I_RADIO_TX_MA               18.50f
#define I_RADIO_RX_MA               8.80f
#define I_SLEEP_EM2_MA              0.0045f
#define I_AHT20_MEAS_MA             0.98f

// Timing per BLE Mesh segment: 3 advertising channels * (~0.45ms air + 0.75ms synth/ramp) = 3.6 ms
#define TX_TIME_PER_SEG_REPEAT_MS   3.60f
// SAR segmented message extra overhead: Block ACK RX + segment scheduling (~6.0 ms per extra seg)
#define SAR_OVERHEAD_PER_SEG_MS     6.00f
// AHT20 ADC conversion duration
#define AHT20_MEAS_TIME_MS          80.0f
// Mesh Relay continuous scanning duty factor (approx 85% RX window in default Mesh node)
#define MESH_RELAY_RX_DUTY          0.85f
// Non-relay idle RX polling duty factor
#define MESH_IDLE_RX_DUTY           0.05f

void mesh_energy_init(mesh_energy_ctx_t *ctx, uint32_t now_ms)
{
  if (ctx == NULL) return;
  memset(ctx, 0, sizeof(*ctx));
  ctx->start_time_ms = now_ms;
}

void mesh_energy_record_tx(mesh_energy_ctx_t *ctx,
                           uint32_t           now_ms,
                           uint32_t           period_ms,
                           uint32_t           cpu_us,
                           uint8_t            wire_bytes,
                           uint8_t            mesh_segments,
                           uint8_t            nettx_repeats,
                           bool               relay_enabled)
{
  (void)now_ms;
  if (ctx == NULL) return;
  if (mesh_segments == 0U) mesh_segments = 1U;
  if (nettx_repeats == 0U) nettx_repeats = 1U;
  if (period_ms < 100U)    period_ms = 100U;

  // 1. CPU active energy: P(mW) * t(us) / 1000 = uJ
  double e_cpu_uj = (double)(I_CPU_ACTIVE_MA * VDD_VOLTS) * ((double)cpu_us / 1000.0);

  // 2. AHT20 sensor measurement energy: P(mW) * t(ms) = uJ
  double e_sensor_uj = (double)(I_AHT20_MEAS_MA * VDD_VOLTS) * (double)AHT20_MEAS_TIME_MS;

  // 3. BLE Mesh RF TX energy (scales directly with SAR segment count!)
  double tx_ms = (double)mesh_segments * (double)nettx_repeats * (double)TX_TIME_PER_SEG_REPEAT_MS;
  double e_tx_uj = (double)(I_RADIO_TX_MA * VDD_VOLTS) * tx_ms;

  // SAR Block ACK RX overhead if segmented (mesh_segments > 1)
  if (mesh_segments > 1U) {
    double sar_rx_ms = (double)(mesh_segments - 1U) * (double)SAR_OVERHEAD_PER_SEG_MS;
    e_tx_uj += (double)(I_RADIO_RX_MA * VDD_VOLTS) * sar_rx_ms;
  }

  // 4. Background RX / Sleep energy over the sampling period
  double idle_ms = (double)period_ms - tx_ms - ((double)cpu_us / 1000.0);
  if (idle_ms < 0.0) idle_ms = 0.0;
  double rx_duty = relay_enabled ? (double)MESH_RELAY_RX_DUTY : (double)MESH_IDLE_RX_DUTY;
  double e_rx_uj = (double)(I_RADIO_RX_MA * VDD_VOLTS) * (idle_ms * rx_duty)
                 + (double)(I_SLEEP_EM2_MA * VDD_VOLTS) * (idle_ms * (1.0 - rx_duty));

  ctx->pkt_count++;
  ctx->total_segments   += mesh_segments;
  ctx->total_wire_bytes += wire_bytes;
  ctx->energy_cpu_uj    += e_cpu_uj;
  ctx->energy_sensor_uj += e_sensor_uj;
  ctx->energy_tx_uj     += e_tx_uj;
  ctx->energy_rx_uj     += e_rx_uj;

  // Per-packet active energy (CPU + Sensor + RF TX, excluding background relay idle RX)
  ctx->last_pkt_uj = e_cpu_uj + e_sensor_uj + e_tx_uj;
}

void mesh_energy_get_summary(const mesh_energy_ctx_t *ctx,
                             uint32_t                 now_ms,
                             mesh_energy_summary_t   *out)
{
  if ((ctx == NULL) || (out == NULL)) return;
  memset(out, 0, sizeof(*out));

  double total_uj = ctx->energy_cpu_uj + ctx->energy_sensor_uj + ctx->energy_tx_uj + ctx->energy_rx_uj;
  uint32_t elapsed_ms = (now_ms > ctx->start_time_ms) ? (now_ms - ctx->start_time_ms) : 1000U;
  if (elapsed_ms < 500U) elapsed_ms = 500U;

  // Average power (mW) = total_uJ / elapsed_ms
  double avg_mw = total_uj / (double)elapsed_ms;
  out->avg_power_mw   = (float)avg_mw;
  out->avg_current_ma = (float)(avg_mw / (double)VDD_VOLTS);

  double total_mj = total_uj / 1000.0;
  out->total_energy_mj = (total_mj > 65535.0) ? 65535U : (uint16_t)(total_mj + 0.5);

  if (ctx->pkt_count > 0U) {
    double active_per_pkt = (ctx->energy_cpu_uj + ctx->energy_sensor_uj + ctx->energy_tx_uj)
                            / (double)ctx->pkt_count;
    out->energy_per_pkt_uj = (active_per_pkt > 65535.0) ? 65535U : (uint16_t)(active_per_pkt + 0.5);
    out->avg_pkt_bytes     = (float)ctx->total_wire_bytes / (float)ctx->pkt_count;

    // Baseline 19-byte uncompressed secured packet uses 3 BLE Mesh segments
    double base_tx_uj_per_pkt = (3.0 * 2.0 * (double)TX_TIME_PER_SEG_REPEAT_MS * (double)(I_RADIO_TX_MA * VDD_VOLTS))
                              + (2.0 * (double)SAR_OVERHEAD_PER_SEG_MS * (double)(I_RADIO_RX_MA * VDD_VOLTS));
    double actual_tx_uj_per_pkt = ctx->energy_tx_uj / (double)ctx->pkt_count;
    if (base_tx_uj_per_pkt > 0.0) {
      double saved = ((base_tx_uj_per_pkt - actual_tx_uj_per_pkt) / base_tx_uj_per_pkt) * 100.0;
      if (saved < 0.0) saved = 0.0;
      if (saved > 100.0) saved = 100.0;
      out->tx_energy_saved_pct = (float)saved;
    }
  }
}
