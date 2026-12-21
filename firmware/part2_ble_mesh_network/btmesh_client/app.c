/***************************************************************************//**
 * @file app.c
 * @brief Core application logic for BLE Mesh Vendor Client Node (Câu 3).
 *
 * Chức năng hoàn chỉnh:
 *   1. Kết nối trực tiếp cảm biến AHT20 qua I2C0 (PB00-SCL, PB01-SDA) - non-blocking
 *   2. Xử lý dữ liệu số (DSP): RAW / Moving Average (5) / EMA (0.3) / Median (3)
 *      + kiểm tra dải vật lý + chống nhiễu đột biến + LED1 (PD03) cảnh báo ngưỡng nhiệt
 *   3. Nén dữ liệu thích nghi: NONE (19B) / BITPACK (10B) / DELTA (8B unsegmented!)
 *   4. Bảo mật đa lớp: BLE Mesh NetKey+AppKey + E2E AES-128-CCM (32-bit MIC + Anti-Replay)
 *   5. Đánh giá hệ thống:
 *      - Năng lượng tiêu thụ (EFR32MG21 calibrated energy profiler: mW, uJ/pkt, mJ)
 *      - Độ trễ gói tin (RTT / 2 chính xác nhờ ACK phản hồi từ Server)
 *      - Kiểm thử tấn công bảo mật từ xa (TEST:TAMPER, TEST:REPLAY, TEST:BADKEY)
 *   6. Điều khiển từ xa qua BLE Mesh (PC -> UART -> Server -> Mesh -> Client)
 *      và qua UART VCOM cục bộ trên Client.
 ******************************************************************************/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "em_common.h"
#include "em_cmu.h"
#include "em_gpio.h"
#include "em_device.h"
#include "app_assert.h"
#include "app_log.h"
#include "sl_status.h"
#include "app.h"
#include "gatt_db.h"

#include "sl_btmesh_api.h"
#include "sl_bt_api.h"
#include "app_timer.h"
#include "sl_sleeptimer.h"
#include "sl_iostream.h"
#include "sl_iostream_init_usart_instances.h"
#include "sl_simple_button.h"
#include "sl_simple_button_instances.h"

#include "my_model_def.h"
#include "i2c_bus.h"
#include "aht20.h"
#include "mesh_dsp.h"
#include "mesh_crypto.h"
#include "mesh_codec.h"
#include "mesh_energy.h"

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#define lcd_print(...) sl_btmesh_LCD_write(__VA_ARGS__)
#else
#define lcd_print(...)
#endif

/* ============================================================================
 * Hardware & Timing Constants
 * ============================================================================ */
#define NAME_BUF_LEN                    20
#define ALERT_LED_PORT                  gpioPortD
#define ALERT_LED_PIN                   3       // LED1 trên BRD4001A
#define AHT20_CONV_DELAY_MS             85U     // Thời gian chuyển đổi ADC AHT20
#define DEFAULT_SAMPLE_PERIOD_MS        2000U   // Chu kỳ lấy mẫu mặc định: 2s
#define EVAL_REPORT_EVERY_N_PKTS        5U      // Gửi báo cáo đánh giá mỗi 5 gói
#define TX_HIST_SIZE                    16U     // Ring buffer đo RTT/Delay
#define LOCAL_UART_RX_MAX               96U

/* ============================================================================
 * Vendor Model Configuration
 * ============================================================================ */
static my_model_t my_model = {
  .elem_index = PRIMARY_ELEMENT,
  .vendor_id  = VENDOR_ID,
  .model_id   = MY_VENDOR_CLIENT_ID,
  .publish    = 1,
  .opcodes_len = 4,
  .opcodes_data = {
    OPCODE_AHT20_DATA,
    OPCODE_EVAL_ACK,
    OPCODE_EVAL_REPORT,
    OPCODE_REMOTE_CFG
  }
};

/* ============================================================================
 * Client Runtime State
 * ============================================================================ */
typedef struct {
  uint32_t sample_period_ms;
  uint8_t  filter_mode;
  uint8_t  comp_mode;
  uint8_t  sec_mode;
  float    temp_alert_thresh;
} client_cfg_t;

static client_cfg_t s_cfg = {
  .sample_period_ms  = DEFAULT_SAMPLE_PERIOD_MS,
  .filter_mode       = MESH_FILTER_MOVING_AVG,
  .comp_mode         = MESH_COMP_DELTA,
  .sec_mode          = MESH_SEC_AES_CCM,
  .temp_alert_thresh = 35.0f
};

typedef struct {
  uint16_t seq_num;
  uint32_t tx_ms;
  bool     in_use;
} tx_stamp_t;

static uint16_t           s_my_address     = 0U;
static bool               s_is_provisioned = false;
static bool               s_i2c_started    = false;
static uint16_t           s_seq_num        = 0U;
static uint32_t           s_sim_counter    = 0U;

static app_timer_t        s_sample_timer;
static app_timer_t        s_aht_conv_timer;
static app_timer_t        s_reset_timer;

static volatile bool      s_sample_due     = false;
static volatile bool      s_aht_conv_done  = false;
static bool               s_aht_waiting    = false;
static bool               s_aht_triggered  = false;

static mesh_delta_state_t s_delta_st;
static mesh_energy_ctx_t  s_energy_ctx;

// Latency (RTT/2) & Security Test State
static tx_stamp_t         s_tx_hist[TX_HIST_SIZE];
static uint16_t           s_tx_total       = 0U;
static uint16_t           s_ack_received   = 0U;
static uint16_t           s_delay_last_ms  = 0U;
static uint32_t           s_delay_sum_ms   = 0U;
static uint16_t           s_delay_max_ms   = 0U;
static uint16_t           s_last_crypto_us = 0U;

static bool               s_inject_tamper  = false;
static bool               s_inject_badkey  = false;
static uint8_t            s_last_wire_pkt[MESH_FRAME_MAX_LEN];
static uint8_t            s_last_wire_len  = 0U;

// Local UART CLI buffer
static char               s_uart_line[LOCAL_UART_RX_MAX];
static uint16_t           s_uart_len = 0U;

/* ============================================================================
 * Helper Utilities
 * ============================================================================ */
static uint32_t get_uptime_ms(void)
{
  uint64_t ms = 0;
  sl_sleeptimer_tick64_to_ms(sl_sleeptimer_get_tick_count64(), &ms);
  return (uint32_t)ms;
}

static void dwt_cycle_init(void)
{
#if defined(CoreDebug) && defined(DWT)
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
#endif
}

static uint32_t dwt_get_cycles(void)
{
#if defined(DWT)
  return DWT->CYCCNT;
#else
  return (uint32_t)sl_sleeptimer_get_tick_count();
#endif
}

static uint32_t dwt_cycles_to_us(uint32_t cycles)
{
#if defined(DWT)
  // HFXO = 38.4 MHz -> 38.4 cycles/us
  return (uint32_t)((cycles + 19UL) / 38UL);
#else
  return (uint32_t)((cycles * 1000000UL) / 32768UL);
#endif
}

static void split_2dec(float val, int *ip, int *dp)
{
  int scaled = (int)(val * 100.0f);
  *ip = scaled / 100;
  *dp = abs(scaled % 100);
}

static const char *comp_mode_short(uint8_t m)
{
  switch (m) {
    case MESH_COMP_NONE:    return "RAW";
    case MESH_COMP_BITPACK: return "BPK";
    case MESH_COMP_DELTA:   return "DLT";
    default:                return "?";
  }
}

static void reset_eval_stats(void)
{
  s_tx_total       = 0U;
  s_ack_received   = 0U;
  s_delay_last_ms  = 0U;
  s_delay_sum_ms   = 0U;
  s_delay_max_ms   = 0U;
  s_last_crypto_us = 0U;
  memset(s_tx_hist, 0, sizeof(s_tx_hist));
  mesh_delta_state_reset(&s_delta_st);
  mesh_energy_init(&s_energy_ctx, get_uptime_ms());
}

static void update_lcd_status(const mesh_aht20_sample_t *aht,
                              const mesh_sensor_frame_t *frame)
{
  char buf[24];
  if (aht != NULL && aht->valid) {
    int ti = 0, td = 0, hi = 0, hd = 0;
    split_2dec(aht->temperature, &ti, &td);
    split_2dec(aht->humidity, &hi, &hd);
    snprintf(buf, sizeof(buf), "T:%d.%02dC H:%d.%02d%%", ti, td, hi, hd);
    lcd_print(buf, 4);
  } else {
    lcd_print("AHT20: NO SENSOR", 4);
  }

  snprintf(buf, sizeof(buf), "%s %s %s",
           comp_mode_short(s_cfg.comp_mode),
           (s_cfg.sec_mode == MESH_SEC_AES_CCM) ? "AES" : "PLN",
           mesh_dsp_mode_name(s_cfg.filter_mode));
  lcd_print(buf, 5);

  if (frame != NULL) {
    snprintf(buf, sizeof(buf), "Seq:%u %uB %uSeg",
             (unsigned int)frame->seq_num,
             (unsigned int)frame->wire_len,
             (unsigned int)frame->mesh_segments);
    lcd_print(buf, 6);
  }

  mesh_energy_summary_t es;
  mesh_energy_get_summary(&s_energy_ctx, get_uptime_ms(), &es);
  int pi = (int)es.avg_power_mw;
  int pd = abs((int)(es.avg_power_mw * 10.0f) % 10);
  snprintf(buf, sizeof(buf), "Dly:%ums %d.%dmW",
           (unsigned int)s_delay_last_ms, pi, pd);
  lcd_print(buf, 7);

  snprintf(buf, sizeof(buf), "E:%uuJ/p %s",
           (unsigned int)es.energy_per_pkt_uj,
           (frame != NULL && frame->alert) ? "!ALERT!" : "OK");
  lcd_print(buf, 8);
}

/* ============================================================================
 * Hardware Init (AHT20 I2C0 on PB00/PB01 AFTER Boot Reset Check)
 * ============================================================================ */
static void start_aht20_hardware(void)
{
  if (s_i2c_started) {
    return;
  }
  // Tắt hoàn toàn button interrupt trên PB00/PB01 trước khi chuyển sang I2C0
  sl_simple_button_disable(&sl_button_btn0);
  sl_simple_button_disable(&sl_button_btn1);

#if (AHT20_SIM_MODE != 2)
  i2c_bus_scan();
  (void)aht20_init();
#else
  app_log("[AHT20] Running in Simulation Mode (AHT20_SIM_MODE=2)\r\n");
#endif
  s_i2c_started = true;
}

/* ============================================================================
 * BLE Mesh Publish Helpers
 * ============================================================================ */
static sl_status_t publish_vendor_msg(uint8_t opcode, const uint8_t *data, uint8_t len)
{
  sl_status_t sc = sl_btmesh_vendor_model_set_publication(my_model.elem_index,
                                                          my_model.vendor_id,
                                                          my_model.model_id,
                                                          opcode,
                                                          1,
                                                          len,
                                                          data);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] Set publication failed (op=0x%02X, sc=0x%04lX)\r\n",
            opcode, (unsigned long)sc);
    return sc;
  }

  sc = sl_btmesh_vendor_model_publish(my_model.elem_index,
                                      my_model.vendor_id,
                                      my_model.model_id);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] Publish failed (op=0x%02X, sc=0x%04lX)\r\n",
            opcode, (unsigned long)sc);
  }
  return sc;
}

static void send_eval_report(void)
{
  if (!s_is_provisioned) return;

  mesh_energy_summary_t es;
  mesh_energy_get_summary(&s_energy_ctx, get_uptime_ms(), &es);

  mesh_eval_report_t rep;
  memset(&rep, 0, sizeof(rep));
  rep.tx_total          = s_tx_total;
  rep.ack_received      = s_ack_received;
  rep.delay_last_ms     = s_delay_last_ms;
  rep.delay_avg_ms      = (s_ack_received > 0U)
                          ? (uint16_t)(s_delay_sum_ms / s_ack_received) : 0U;
  rep.delay_max_ms      = s_delay_max_ms;
  rep.avg_power_mw_x10  = (uint16_t)(es.avg_power_mw * 10.0f + 0.5f);
  rep.energy_per_pkt_uj = es.energy_per_pkt_uj;
  rep.total_energy_mj   = es.total_energy_mj;
  rep.crypto_time_us    = s_last_crypto_us;
  rep.avg_pkt_bytes_x10 = (uint8_t)((es.avg_pkt_bytes * 10.0f > 255.0f)
                                    ? 255U : (uint8_t)(es.avg_pkt_bytes * 10.0f + 0.5f));
  rep.cfg_packed        = (uint8_t)(((s_cfg.comp_mode & 0x03U) << 6)
                                    | ((s_cfg.sec_mode & 0x01U) << 5)
                                    | ((s_cfg.filter_mode & 0x03U) << 3));

  sl_status_t sc = publish_vendor_msg(OPCODE_EVAL_REPORT,
                                      (const uint8_t *)&rep,
                                      (uint8_t)sizeof(rep));
  if (sc == SL_STATUS_OK) {
    app_log("[EVAL] Report sent: TX=%u ACK=%u Delay(avg=%u max=%u)ms Pwr=%u.%umW E=%uuJ/pkt Crypto=%uus\r\n",
            (unsigned int)rep.tx_total,
            (unsigned int)rep.ack_received,
            (unsigned int)rep.delay_avg_ms,
            (unsigned int)rep.delay_max_ms,
            (unsigned int)(rep.avg_power_mw_x10 / 10U),
            (unsigned int)(rep.avg_power_mw_x10 % 10U),
            (unsigned int)rep.energy_per_pkt_uj,
            (unsigned int)rep.crypto_time_us);
  }
}

/* ============================================================================
 * Non-Blocking AHT20 Sampling -> DSP -> Compression -> AES-128-CCM -> Publish
 * ============================================================================ */
static void sample_timer_cb(app_timer_t *handle, void *data)
{
  (void)handle;
  (void)data;
  s_sample_due = true;
}

static void aht_conv_timer_cb(app_timer_t *handle, void *data)
{
  (void)handle;
  (void)data;
  s_aht_conv_done = true;
}

static void restart_sample_timer(void)
{
  (void)app_timer_stop(&s_sample_timer);
  if (s_is_provisioned && (s_cfg.sample_period_ms >= 500U)) {
    (void)app_timer_start(&s_sample_timer,
                          s_cfg.sample_period_ms,
                          sample_timer_cb,
                          NULL,
                          true);
  }
}

static void finish_sample_and_publish(bool aht_ready)
{
  uint32_t cyc_start = dwt_get_cycles();
  uint32_t now_ms    = get_uptime_ms();
  s_sim_counter++;

  // 1. Fetch AHT20 sensor reading (real I2C0 hardware or sim fallback per AHT20_SIM_MODE)
  aht20_data_t hw_aht;
  memset(&hw_aht, 0, sizeof(hw_aht));

#if (AHT20_SIM_MODE == 2)
  (void)aht_ready;
  sl_status_t sc_aht = SL_STATUS_FAIL;
#else
  sl_status_t sc_aht = aht_ready ? aht20_fetch(&hw_aht) : SL_STATUS_FAIL;
#endif

  if (sc_aht != SL_STATUS_OK) {
#if (AHT20_SIM_MODE >= 1)
    float phase = (float)s_sim_counter * 0.25f;
    hw_aht.temperature = 28.40f + 0.65f * sinf(phase);
    hw_aht.humidity    = 64.50f + 1.80f * cosf(phase * 0.7f);
    hw_aht.temp_x100   = (int16_t)(hw_aht.temperature * 100.0f);
    hw_aht.hum_x100    = (uint16_t)(hw_aht.humidity * 100.0f);
    hw_aht.valid       = true;
#else
    hw_aht.valid       = false;
#endif
  }

  // 2. Digital Signal Processing (Filter + Range Check + Spike Rejection)
  mesh_aht20_sample_t raw_s = {
    .temperature = hw_aht.temperature,
    .humidity    = hw_aht.humidity,
    .temp_x100   = hw_aht.temp_x100,
    .hum_x100    = hw_aht.hum_x100,
    .valid       = hw_aht.valid
  };
  mesh_aht20_sample_t filt_s;
  mesh_dsp_apply(s_cfg.filter_mode, &raw_s, &filt_s);

  // 3. Temperature Threshold Alert -> LED1 (PD03)
  bool alert = (filt_s.valid && (filt_s.temperature >= s_cfg.temp_alert_thresh));
  if (alert) {
    GPIO_PinOutSet(ALERT_LED_PORT, ALERT_LED_PIN);
  } else {
    GPIO_PinOutClear(ALERT_LED_PORT, ALERT_LED_PIN);
  }

  // 4. Compression + AES-128-CCM Security Envelope
  s_seq_num++;
  mesh_sensor_frame_t frame;
  memset(&frame, 0, sizeof(frame));
  frame.temperature = filt_s.temperature;
  frame.humidity    = filt_s.humidity;
  frame.uptime_ms   = now_ms;
  frame.seq_num     = s_seq_num;
  frame.comp_mode   = s_cfg.comp_mode;
  frame.sec_mode    = s_cfg.sec_mode;
  frame.filter_mode = s_cfg.filter_mode;
  frame.valid       = filt_s.valid;
  frame.alert       = alert;

  bool do_tamper = s_inject_tamper;
  bool do_badkey = s_inject_badkey;
  s_inject_tamper = false;
  s_inject_badkey = false;

  uint8_t wire_buf[MESH_FRAME_MAX_LEN];
  uint8_t wire_len = 0U;

  uint32_t cyc_crypto0 = dwt_get_cycles();
  bool enc_ok = mesh_codec_encode_sensor(&s_delta_st,
                                         s_my_address,
                                         &frame,
                                         do_tamper,
                                         do_badkey,
                                         wire_buf,
                                         &wire_len);
  uint32_t cyc_crypto1 = dwt_get_cycles();
  s_last_crypto_us = (uint16_t)dwt_cycles_to_us(cyc_crypto1 - cyc_crypto0);

  if (!enc_ok) {
    app_log("[CODEC] Encode failed!\r\n");
    return;
  }

  // Save last legitimate packet so CFG_CMD_TEST_REPLAY can replay it
  if (!do_tamper && !do_badkey) {
    memcpy(s_last_wire_pkt, wire_buf, wire_len);
    s_last_wire_len = wire_len;
  }

  // 5. Record TX timestamp for RTT/Delay calculation
  tx_stamp_t *slot = &s_tx_hist[s_seq_num % TX_HIST_SIZE];
  slot->seq_num = s_seq_num;
  slot->tx_ms   = get_uptime_ms();
  slot->in_use  = true;

  // 6. Publish over BLE Mesh Vendor Model (to CUSTOM_CTRL_GRP_ADDR = 0xC002)
  sl_status_t sc = publish_vendor_msg(OPCODE_AHT20_DATA, wire_buf, wire_len);

  uint32_t cpu_us = dwt_cycles_to_us(dwt_get_cycles() - cyc_start);
  if (sc == SL_STATUS_OK) {
    s_tx_total++;
    mesh_energy_record_tx(&s_energy_ctx,
                          now_ms,
                          s_cfg.sample_period_ms,
                          cpu_us,
                          wire_len,
                          frame.mesh_segments,
                          2U,    // nettx_count=1 -> 2 transmissions/segment
                          true); // relay enabled

    int ti = 0, td = 0, hi = 0, hd = 0;
    split_2dec(filt_s.temperature, &ti, &td);
    split_2dec(filt_s.humidity, &hi, &hd);
    app_log("[TX] seq=%u T=%d.%02dC H=%d.%02d%% ok=%u mode=%s(%s) sec=%u len=%uB/%uB seg=%u crypto=%uus%s\r\n",
            (unsigned int)frame.seq_num,
            ti, td, hi, hd,
            (unsigned int)(filt_s.valid ? 1U : 0U),
            comp_mode_short(frame.comp_mode),
            frame.is_delta ? "DELTA" : "FULL",
            (unsigned int)frame.sec_mode,
            (unsigned int)frame.wire_len,
            (unsigned int)frame.raw_len,
            (unsigned int)frame.mesh_segments,
            (unsigned int)s_last_crypto_us,
            do_tamper ? " [TAMPER_TEST]" : (do_badkey ? " [BADKEY_TEST]" : ""));
  }

  update_lcd_status(&filt_s, &frame);

  // Periodically publish Evaluation Summary Report (Energy + Delay)
  if ((s_tx_total > 0U) && ((s_tx_total % EVAL_REPORT_EVERY_N_PKTS) == 0U)) {
    send_eval_report();
  }
}

static void start_sample_cycle(void)
{
  if (!s_is_provisioned) return;

#if (AHT20_SIM_MODE == 2)
  finish_sample_and_publish(false);
#else
  if (aht20_trigger() == SL_STATUS_OK) {
    s_aht_waiting   = true;
    s_aht_triggered = true;
    sl_status_t sc = app_timer_start(&s_aht_conv_timer,
                                     AHT20_CONV_DELAY_MS,
                                     aht_conv_timer_cb,
                                     NULL,
                                     false);
    if (sc != SL_STATUS_OK) {
      s_aht_waiting   = false;
      s_aht_triggered = false;
      finish_sample_and_publish(false);
    }
  } else {
    s_aht_waiting   = false;
    s_aht_triggered = false;
    finish_sample_and_publish(false);
  }
#endif
}

/* ============================================================================
 * Remote Configuration & Security Test Command Handler
 * ============================================================================ */
static void execute_cfg_command(uint8_t cmd_id, int32_t val)
{
  switch (cmd_id) {
    case CFG_CMD_SET_PERIOD:
      if ((val >= 500) && (val <= 60000)) {
        s_cfg.sample_period_ms = (uint32_t)val;
        restart_sample_timer();
        app_log("[CFG] Period = %lu ms\r\n", (unsigned long)s_cfg.sample_period_ms);
      }
      break;

    case CFG_CMD_SET_FILTER:
      if ((val >= 0) && (val <= 3)) {
        s_cfg.filter_mode = (uint8_t)val;
        app_log("[CFG] Filter = %s\r\n", mesh_dsp_mode_name(s_cfg.filter_mode));
      }
      break;

    case CFG_CMD_SET_COMPRESS:
      if ((val >= 0) && (val <= 2)) {
        s_cfg.comp_mode = (uint8_t)val;
        mesh_delta_state_reset(&s_delta_st);
        app_log("[CFG] Compression = %s\r\n", comp_mode_short(s_cfg.comp_mode));
      }
      break;

    case CFG_CMD_SET_SECURITY:
      if ((val == 0) || (val == 1)) {
        s_cfg.sec_mode = (uint8_t)val;
        mesh_delta_state_reset(&s_delta_st);
        app_log("[CFG] Security = %s\r\n",
                (s_cfg.sec_mode == MESH_SEC_AES_CCM) ? "AES-128-CCM" : "NONE");
      }
      break;

    case CFG_CMD_SET_THRESH:
      if ((val >= -2000) && (val <= 10000)) {
        s_cfg.temp_alert_thresh = (float)val / 100.0f;
        app_log("[CFG] Temp Alert Threshold = %ld.%02ld C\r\n",
                (long)(val / 100), (long)abs((int)(val % 100)));
      }
      break;

    case CFG_CMD_GET_NOW:
      app_log("[CFG] Immediate sample requested\r\n");
      s_sample_due = true;
      break;

    case CFG_CMD_GET_EVAL:
      send_eval_report();
      break;

    case CFG_CMD_RESET_STATS:
      reset_eval_stats();
      mesh_dsp_reset();
      app_log("[CFG] Stats & filter reset\r\n");
      break;

    case CFG_CMD_TEST_TAMPER:
      s_inject_tamper = true;
      s_sample_due    = true;
      app_log("[SEC_TEST] Injecting 1-bit TAMPER into next packet!\r\n");
      break;

    case CFG_CMD_TEST_REPLAY:
      if (s_last_wire_len > 0U) {
        app_log("[SEC_TEST] Injecting REPLAY attack (re-sending previous packet, len=%uB)!\r\n",
                (unsigned int)s_last_wire_len);
        (void)publish_vendor_msg(OPCODE_AHT20_DATA, s_last_wire_pkt, s_last_wire_len);
      } else {
        app_log("[SEC_TEST] No previous packet cached yet for replay!\r\n");
      }
      break;

    case CFG_CMD_TEST_BADKEY:
      s_inject_badkey = true;
      s_sample_due    = true;
      app_log("[SEC_TEST] Injecting WRONG KEY into next packet!\r\n");
      break;

    default:
      app_log("[CFG] Unknown cmd_id=%u\r\n", (unsigned int)cmd_id);
      break;
  }
}

/* ============================================================================
 * Reset Helpers
 * ============================================================================ */
static void reset_timer_cb(app_timer_t *handle, void *data)
{
  (void)handle;
  (void)data;
  sl_bt_system_reboot();
}

static void factory_reset(void)
{
  app_log("[SYS] Factory reset...\r\n");
  lcd_print("Factory reset...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
  sl_btmesh_node_reset();
  (void)app_timer_start(&s_reset_timer, 150, reset_timer_cb, NULL, false);
}

/* ============================================================================
 * Optional Local VCOM CLI on Client (for direct debugging / I2C scan / reset)
 * ============================================================================ */
static void handle_local_uart_cmd(char *line)
{
  line[strcspn(line, "\r\n")] = '\0';
  if (line[0] == '\0') return;

  if (strcmp(line, "SCAN:I2C") == 0) {
    i2c_bus_scan();
  } else if (strcmp(line, "GET:NOW") == 0) {
    execute_cfg_command(CFG_CMD_GET_NOW, 0);
  } else if (strcmp(line, "GET:EVAL") == 0) {
    execute_cfg_command(CFG_CMD_GET_EVAL, 0);
  } else if (strcmp(line, "RESET:STATS") == 0) {
    execute_cfg_command(CFG_CMD_RESET_STATS, 0);
  } else if (strcmp(line, "RESET:NODE") == 0) {
    factory_reset();
  } else if (strcmp(line, "TEST:TAMPER") == 0) {
    execute_cfg_command(CFG_CMD_TEST_TAMPER, 0);
  } else if (strcmp(line, "TEST:REPLAY") == 0) {
    execute_cfg_command(CFG_CMD_TEST_REPLAY, 0);
  } else if (strcmp(line, "TEST:BADKEY") == 0) {
    execute_cfg_command(CFG_CMD_TEST_BADKEY, 0);
  } else if (strncmp(line, "SET:PERIOD=", 11) == 0) {
    execute_cfg_command(CFG_CMD_SET_PERIOD, (int32_t)strtol(line + 11, NULL, 10));
  } else if (strncmp(line, "SET:FILTER=", 11) == 0) {
    execute_cfg_command(CFG_CMD_SET_FILTER, (int32_t)strtol(line + 11, NULL, 10));
  } else if (strncmp(line, "SET:COMPRESS=", 13) == 0) {
    execute_cfg_command(CFG_CMD_SET_COMPRESS, (int32_t)strtol(line + 13, NULL, 10));
  } else if (strncmp(line, "SET:SECURITY=", 13) == 0) {
    execute_cfg_command(CFG_CMD_SET_SECURITY, (int32_t)strtol(line + 13, NULL, 10));
  } else {
    app_log("[CLI] Commands: SCAN:I2C | GET:NOW | GET:EVAL | SET:PERIOD=ms | SET:FILTER=0..3 | SET:COMPRESS=0..2 | SET:SECURITY=0..1 | TEST:TAMPER | TEST:REPLAY | TEST:BADKEY | RESET:STATS | RESET:NODE\r\n");
  }
}

static void poll_local_uart(void)
{
  char ch = 0;
  size_t n = 0;
  while (sl_iostream_read(sl_iostream_vcom_handle, &ch, 1, &n) == SL_STATUS_OK) {
    if (n == 0U) break;
    if ((ch == '\n') || (ch == '\r')) {
      if (s_uart_len > 0U) {
        s_uart_line[s_uart_len] = '\0';
        handle_local_uart_cmd(s_uart_line);
        s_uart_len = 0U;
      }
    } else if (s_uart_len < (LOCAL_UART_RX_MAX - 1U)) {
      s_uart_line[s_uart_len++] = ch;
    } else {
      s_uart_len = 0U;
    }
  }
}

/* ============================================================================
 * Device Name & Provisioned Node Setup
 * ============================================================================ */
static void set_device_name(bd_addr *addr)
{
  char name[NAME_BUF_LEN];
  snprintf(name, NAME_BUF_LEN, "Client %02x:%02x", addr->addr[1], addr->addr[0]);
  app_log("Device name: '%s'\r\n", name);
  (void)sl_bt_gatt_server_write_attribute_value(gattdb_device_name,
                                                0,
                                                strlen(name),
                                                (uint8_t *)name);
  lcd_print(name, SL_BTMESH_WSTK_LCD_ROW_NAME_CFG_VAL);
}

static void initialize_client_settings(void)
{
  sl_status_t sc;
  app_log("[MESH] Configuring provisioned Client node...\r\n");

  // Enable Relay (count=2 -> 3 relay repeats, interval=1 -> 20ms)
  sc = sl_btmesh_test_set_relay(1, 2, 1);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] test_set_relay warn: 0x%04lX\r\n", (unsigned long)sc);
  }

  // Network TX: count=1 (2 transmissions per PDU), interval=2 (30ms)
  sc = sl_btmesh_test_set_nettx(1, 2);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] test_set_nettx warn: 0x%04lX\r\n", (unsigned long)sc);
  }

  uint16_t node_addr = 0;
  if (sl_btmesh_node_get_element_address(my_model.elem_index, &node_addr) == SL_STATUS_OK) {
    s_my_address = node_addr;
    app_log("[MESH] Client Unicast Address: 0x%04X\r\n", s_my_address);
  }

  s_is_provisioned = true;
  reset_eval_stats();
  restart_sample_timer();

  // Trigger first AHT20 sample quickly after joining mesh
  s_sample_due = true;

  char status_buf[24];
  snprintf(status_buf, sizeof(status_buf), "Ready 0x%04X", s_my_address);
  lcd_print(status_buf, SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
  lcd_print("AHT20+DSP+AES-CCM", 3);
}

/* ============================================================================
 * Application Lifecycle Callbacks
 * ============================================================================ */
SL_WEAK void app_init(void)
{
  CMU_ClockEnable(cmuClock_GPIO, true);
  GPIO_PinModeSet(ALERT_LED_PORT, ALERT_LED_PIN, gpioModePushPull, 0);

  dwt_cycle_init();
  mesh_crypto_init();
  mesh_dsp_reset();
  mesh_delta_state_reset(&s_delta_st);
  mesh_energy_init(&s_energy_ctx, 0U);

  app_log("\r\n==================================================\r\n");
  app_log(" BLE-MESH CAU 3 | VENDOR CLIENT + AHT20 (I2C0)\r\n");
  app_log(" DSP Filter | Delta BitPack | AES-128-CCM | Eval\r\n");
  app_log("==================================================\r\n");
}

SL_WEAK void app_process_action(void)
{
  poll_local_uart();

  if (s_aht_conv_done) {
    s_aht_conv_done = false;
    s_aht_waiting   = false;
    bool ok = s_aht_triggered;
    s_aht_triggered = false;
    finish_sample_and_publish(ok);
  } else if (s_sample_due && !s_aht_waiting && s_is_provisioned) {
    s_sample_due = false;
    start_sample_cycle();
  }
}

/* ============================================================================
 * Bluetooth LE Event Handler
 * ============================================================================ */
void sl_bt_on_event(struct sl_bt_msg *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      // Kiểm tra nhấn giữ PB0/PB1 khi reset TRƯỚC khi khởi tạo I2C0 trên PB00/PB01
      if ((sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED)
          || (sl_simple_button_get_state(&sl_button_btn1) == SL_SIMPLE_BUTTON_PRESSED)) {
        factory_reset();
        break;
      }

      // Khởi tạo I2C0 (PB00/PB01) & cảm biến AHT20 (tắt ngắt BTN0/BTN1 tránh xung đột)
      start_aht20_hardware();

      app_log("[MESH] Initializing BLE Mesh Node...\r\n");
      sc = sl_btmesh_node_init();
      switch (sc) {
        case SL_STATUS_OK:
          break;
        case SL_STATUS_ALREADY_INITIALIZED:
          app_log("[MESH] Node already initialized\r\n");
          break;
        default:
          app_assert_status_f(sc, "Failed to init node\r\n");
      }
      break;

    default:
      break;
  }
}

/* ============================================================================
 * Bluetooth Mesh Event Handler
 * ============================================================================ */
void sl_btmesh_on_event(sl_btmesh_msg_t *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_btmesh_evt_node_initialized_id: {
      app_log("[MESH] Node initialized.\r\n");
      sc = sl_btmesh_vendor_model_init(my_model.elem_index,
                                       my_model.vendor_id,
                                       my_model.model_id,
                                       my_model.publish,
                                       my_model.opcodes_len,
                                       my_model.opcodes_data);
      app_assert_status_f(sc, "Failed to initialize vendor model\r\n");

      bd_addr address;
      uint8_t address_type;
      sc = sl_bt_system_get_identity_address(&address, &address_type);
      app_assert_status_f(sc, "Failed to get Bluetooth address\r\n");
      set_device_name(&address);

      if (evt->data.evt_node_initialized.provisioned) {
        app_log("[MESH] Already provisioned.\r\n");
        initialize_client_settings();
      } else {
        app_log("[MESH] Unprovisioned - sending beacons...\r\n");
        lcd_print("Unprovisioned", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
        lcd_print("Wait Provisioner", 3);
      }
      break;
    }

    case sl_btmesh_evt_node_provisioned_id:
      app_log("[MESH] Provisioned! Addr=0x%04X IV=0x%lx\r\n",
              evt->data.evt_node_provisioned.address,
              (unsigned long)evt->data.evt_node_provisioned.iv_index);
      s_my_address = evt->data.evt_node_provisioned.address;
      initialize_client_settings();
      break;

    case sl_btmesh_evt_node_provisioning_started_id:
      app_log("[MESH] Provisioning started...\r\n");
      lcd_print("Provisioning...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_provisioning_failed_id:
      app_log("[MESH] Provisioning failed: 0x%04X\r\n",
              evt->data.evt_node_provisioning_failed.result);
      lcd_print("Prov failed", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_model_config_changed_id:
      app_log("[MESH] Model config changed (state=%d, model=0x%04X)\r\n",
              evt->data.evt_node_model_config_changed.node_config_state,
              evt->data.evt_node_model_config_changed.model_id);
      // Force keyframe once publication/subscription is bound
      s_delta_st.force_keyframe = true;
      break;

    case sl_btmesh_evt_vendor_model_receive_id: {
      sl_btmesh_evt_vendor_model_receive_t *rx =
          (sl_btmesh_evt_vendor_model_receive_t *)&evt->data;

      if (rx->opcode == OPCODE_EVAL_ACK && rx->payload.len >= 3U) {
        uint16_t ack_seq   = (uint16_t)rx->payload.data[0]
                           | ((uint16_t)rx->payload.data[1] << 8);
        uint8_t  ack_flags = rx->payload.data[2];

        tx_stamp_t *slot = &s_tx_hist[ack_seq % TX_HIST_SIZE];
        if (slot->in_use && (slot->seq_num == ack_seq)) {
          uint32_t rtt_ms = get_uptime_ms() - slot->tx_ms;
          uint16_t one_way_ms = (uint16_t)((rtt_ms + 1UL) / 2UL);
          slot->in_use = false;

          s_ack_received++;
          s_delay_last_ms = one_way_ms;
          s_delay_sum_ms += one_way_ms;
          if (one_way_ms > s_delay_max_ms) {
            s_delay_max_ms = one_way_ms;
          }
          app_log("[ACK] seq=%u RTT=%lums Delay=%ums status=0x%02X\r\n",
                  (unsigned int)ack_seq,
                  (unsigned long)rtt_ms,
                  (unsigned int)one_way_ms,
                  (unsigned int)ack_flags);
        }

        if (ack_flags == EVAL_ACK_NEED_KEYFRAME) {
          s_delta_st.force_keyframe = true;
          app_log("[CODEC] Server requested fresh Keyframe\r\n");
        }
      } else if (rx->opcode == OPCODE_REMOTE_CFG && rx->payload.len >= 5U) {
        uint8_t cmd_id = rx->payload.data[0];
        int32_t val = (int32_t)((uint32_t)rx->payload.data[1]
                              | ((uint32_t)rx->payload.data[2] << 8)
                              | ((uint32_t)rx->payload.data[3] << 16)
                              | ((uint32_t)rx->payload.data[4] << 24));
        app_log("[MESH_CMD] From 0x%04X cmd=%u val=%ld\r\n",
                rx->source_address, (unsigned int)cmd_id, (long)val);
        execute_cfg_command(cmd_id, val);
      }
      break;
    }

    default:
      break;
  }
}
