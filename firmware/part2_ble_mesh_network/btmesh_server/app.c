/***************************************************************************//**
 * @file app.c
 * @brief Core application logic for BLE Mesh Vendor Server Node (Câu 3).
 *
 * Chức năng hoàn chỉnh:
 *   1. Nhận gói tin từ Vendor Client (trực tiếp hoặc qua Relay Node)
 *   2. Kiểm tra Anti-Replay (cửa sổ trượt 32 gói) + Giải mã & xác thực AES-128-CCM (MIC 32-bit)
 *   3. Giải nén thích nghi (NONE / BITPACK 12-bit / DELTA 6-bit) & tự yêu cầu Keyframe nếu cần
 *   4. Gửi ACK tức thời (OPCODE_EVAL_ACK) để Client đo chính xác độ trễ RTT/2
 *   5. Tính toán & tổng hợp 4 tiêu chí đánh giá hệ thống:
 *      - Tỷ lệ mất gói (PLR %), số gói qua Relay vs trực tiếp
 *      - Độ trễ gói tin (ms), hiệu quả nén (%)
 *      - Năng lượng tiêu thụ (mW, uJ/pkt, mJ) từ báo cáo Client
 *      - Bảo mật (số gói xác thực OK, số gói Tamper/BadKey/Replay bị chặn, thời gian giải mã us)
 *   6. Giao tiếp UART 2 chiều với PC qua VCOM ($<BODY>*<XX>\r\n, 115200 8N1) để:
 *      - Đẩy dữ liệu lên PC -> SQLite / Cloud
 *      - Nhận lệnh cấu hình nóng & kích hoạt kiểm thử tấn công từ PC -> chuyển tiếp xuống Client
 ******************************************************************************/
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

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

#include "app_button_press.h"
#include "sl_simple_button.h"
#include "sl_simple_button_instances.h"

#include "my_model_def.h"
#include "mesh_crypto.h"
#include "mesh_codec.h"

#ifdef SL_CATALOG_BTMESH_WSTK_LCD_PRESENT
#include "sl_btmesh_wstk_lcd.h"
#define lcd_print(...) sl_btmesh_LCD_write(__VA_ARGS__)
#else
#define lcd_print(...)
#endif

/* ============================================================================
 * Hardware & Protocol Constants
 * ============================================================================ */
#define EX_B0_PRESS                     ((1UL) << 5)
#define EX_B0_LONG_PRESS                ((1UL) << 6)
#define EX_B1_PRESS                     ((1UL) << 7)
#define EX_B1_LONG_PRESS                ((1UL) << 8)

#define BUTTON_PRESS_BUTTON_0           0
#define BUTTON_PRESS_BUTTON_1           1

#define ALERT_LED_PORT                  gpioPortD
#define ALERT_LED_PIN                   3       // LED1 cảnh báo vượt ngưỡng nhiệt
#define NAME_BUF_LEN                    20
#define MAX_MESH_CLIENTS                4U
#define UART_RX_LINE_MAX                160U
#define UART_TX_BODY_MAX                220U

/* ============================================================================
 * Vendor Model Configuration
 * ============================================================================ */
static my_model_t my_model = {
  .elem_index  = PRIMARY_ELEMENT,
  .vendor_id   = VENDOR_ID,
  .model_id    = MY_VENDOR_SERVER_ID,
  .publish     = 1,
  .opcodes_len = NUMBER_OF_OPCODES,
  .opcodes_data = {
    OPCODE_SENSOR_LEGACY,
    OPCODE_STUDENT_ID,
    OPCODE_UPTIME_STATUS,
    OPCODE_LED_STATUS,
    OPCODE_AHT20_DATA,
    OPCODE_EVAL_ACK,
    OPCODE_EVAL_REPORT,
    OPCODE_REMOTE_CFG
  }
};

/* ============================================================================
 * Per-Client Session & Evaluation Statistics
 * ============================================================================ */
typedef struct {
  bool               in_use;
  uint16_t           src_addr;
  mesh_delta_state_t delta_st;
  mesh_replay_ctx_t  replay_ctx;

  // Packet Loss & Relay tracking
  bool               seq_started;
  uint16_t           first_seq;
  uint16_t           max_seq;
  uint32_t           rx_ok_count;
  uint32_t           rx_relayed_count;
  uint32_t           rx_direct_count;

  // Compression stats
  uint32_t           total_wire_bytes;
  uint32_t           total_raw_bytes;

  // Security stats
  uint32_t           sec_ok_count;
  uint32_t           sec_auth_fail;
  uint32_t           sec_replay_drop;
  uint16_t           last_decrypt_us;

  // Last decoded sensor reading
  mesh_sensor_frame_t last_frame;
  bool                has_frame;

  // Last Client Evaluation Report (Energy & RTT/2 Delay)
  mesh_eval_report_t  last_eval;
  bool                has_eval;
} client_session_t;

static client_session_t s_clients[MAX_MESH_CLIENTS];
static uint16_t         s_my_address      = 0U;
static bool             s_is_provisioned  = false;
static uint8_t          s_btn_comp_cycle  = MESH_COMP_DELTA;
static app_timer_t      s_reset_timer;

static char             s_uart_rx[UART_RX_LINE_MAX];
static uint16_t         s_uart_rx_len     = 0U;

/* ============================================================================
 * Utility Helpers
 * ============================================================================ */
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

static uint8_t calc_xor_checksum(const char *body)
{
  uint8_t cs = 0U;
  if (body == NULL) return 0U;
  for (size_t i = 0; body[i] != '\0'; i++) {
    cs ^= (uint8_t)body[i];
  }
  return cs;
}

static void send_uart_framed(const char *fmt, ...)
{
  char body[UART_TX_BODY_MAX];
  va_list ap;
  va_start(ap, fmt);
  (void)vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);

  uint8_t cs = calc_xor_checksum(body);
  app_log("$%s*%02X\r\n", body, (unsigned int)cs);
}

static int hex_nibble(char c)
{
  if ((c >= '0') && (c <= '9')) return (int)(c - '0');
  if ((c >= 'A') && (c <= 'F')) return (int)(c - 'A' + 10);
  if ((c >= 'a') && (c <= 'f')) return (int)(c - 'a' + 10);
  return -1;
}

static bool parse_hex_byte(const char *s, uint8_t *out)
{
  if ((s == NULL) || (out == NULL) || (s[0] == '\0') || (s[1] == '\0') || (s[2] != '\0')) {
    return false;
  }
  int hi = hex_nibble(s[0]);
  int lo = hex_nibble(s[1]);
  if ((hi < 0) || (lo < 0)) return false;
  *out = (uint8_t)((hi << 4) | lo);
  return true;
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

/* ============================================================================
 * Client Session & Metrics Helpers
 * ============================================================================ */
static client_session_t *get_or_create_client(uint16_t src_addr)
{
  for (uint8_t i = 0; i < MAX_MESH_CLIENTS; i++) {
    if (s_clients[i].in_use && (s_clients[i].src_addr == src_addr)) {
      return &s_clients[i];
    }
  }
  for (uint8_t i = 0; i < MAX_MESH_CLIENTS; i++) {
    if (!s_clients[i].in_use) {
      memset(&s_clients[i], 0, sizeof(client_session_t));
      s_clients[i].in_use   = true;
      s_clients[i].src_addr = src_addr;
      mesh_delta_state_reset(&s_clients[i].delta_st);
      mesh_replay_reset(&s_clients[i].replay_ctx);
      return &s_clients[i];
    }
  }
  return &s_clients[0];
}

static void reset_all_sessions(void)
{
  for (uint8_t i = 0; i < MAX_MESH_CLIENTS; i++) {
    if (s_clients[i].in_use) {
      uint16_t addr = s_clients[i].src_addr;
      memset(&s_clients[i], 0, sizeof(client_session_t));
      s_clients[i].in_use   = true;
      s_clients[i].src_addr = addr;
      mesh_delta_state_reset(&s_clients[i].delta_st);
      mesh_replay_reset(&s_clients[i].replay_ctx);
    }
  }
}

static void calc_client_plr(const client_session_t *c,
                            uint32_t *lost_out,
                            float *plr_pct_out,
                            float *comp_save_pct_out)
{
  uint32_t lost = 0U;
  float plr = 0.0f;
  float save = 0.0f;

  if (c != NULL && c->seq_started && c->rx_ok_count > 0U) {
    uint32_t expected = (uint32_t)((uint16_t)(c->max_seq - c->first_seq)) + 1UL;
    // Exclude intentionally blocked attack frames from network loss count
    uint32_t accounted = c->rx_ok_count + c->sec_auth_fail;
    if (expected > accounted) {
      lost = expected - accounted;
    }
    if (expected > 0U) {
      plr = ((float)lost * 100.0f) / (float)expected;
    }
    if (c->total_raw_bytes > 0U && c->total_raw_bytes >= c->total_wire_bytes) {
      save = ((float)(c->total_raw_bytes - c->total_wire_bytes) * 100.0f)
             / (float)c->total_raw_bytes;
    }
  }

  if (lost_out)          *lost_out          = lost;
  if (plr_pct_out)       *plr_pct_out       = plr;
  if (comp_save_pct_out) *comp_save_pct_out = save;
}

static void emit_eval_frame(const client_session_t *c)
{
  if (c == NULL || !c->in_use) return;

  uint32_t lost = 0U;
  float plr = 0.0f, save = 0.0f;
  calc_client_plr(c, &lost, &plr, &save);

  int plr_i = 0, plr_d = 0, save_i = 0, save_d = 0;
  split_2dec(plr, &plr_i, &plr_d);
  split_2dec(save, &save_i, &save_d);

  uint16_t pwr_x10 = c->has_eval ? c->last_eval.avg_power_mw_x10 : 0U;

  send_uart_framed("MESH_EVAL,%04X,%u,%u,%u,%u,%u,%u.%u,%u,%u,%u,%u,%lu,%lu,%d.%02d,%lu,%lu,%lu,%d.%02d",
                   (unsigned int)c->src_addr,
                   (unsigned int)(c->has_eval ? c->last_eval.tx_total : 0U),
                   (unsigned int)(c->has_eval ? c->last_eval.ack_received : 0U),
                   (unsigned int)(c->has_eval ? c->last_eval.delay_last_ms : 0U),
                   (unsigned int)(c->has_eval ? c->last_eval.delay_avg_ms : 0U),
                   (unsigned int)(c->has_eval ? c->last_eval.delay_max_ms : 0U),
                   (unsigned int)(pwr_x10 / 10U),
                   (unsigned int)(pwr_x10 % 10U),
                   (unsigned int)(c->has_eval ? c->last_eval.energy_per_pkt_uj : 0U),
                   (unsigned int)(c->has_eval ? c->last_eval.total_energy_mj : 0U),
                   (unsigned int)(c->has_eval ? c->last_eval.crypto_time_us : 0U),
                   (unsigned int)c->last_decrypt_us,
                   (unsigned long)c->rx_ok_count,
                   (unsigned long)lost,
                   plr_i, plr_d,
                   (unsigned long)c->sec_ok_count,
                   (unsigned long)c->sec_auth_fail,
                   (unsigned long)c->sec_replay_drop,
                   save_i, save_d);
}

static void update_server_lcd(const client_session_t *c, const char *sec_banner)
{
  char buf[24];
  if (c != NULL && c->has_frame) {
    int ti = 0, td = 0, hi = 0, hd = 0;
    split_2dec(c->last_frame.temperature, &ti, &td);
    split_2dec(c->last_frame.humidity, &hi, &hd);
    if (c->last_frame.valid) {
      snprintf(buf, sizeof(buf), "T:%d.%02dC H:%d.%02d%%", ti, td, hi, hd);
    } else {
      snprintf(buf, sizeof(buf), "Client: NO AHT20");
    }
    lcd_print(buf, 4);

    snprintf(buf, sizeof(buf), "%s %s %uB #%u",
             comp_mode_short(c->last_frame.comp_mode),
             (c->last_frame.sec_mode == MESH_SEC_AES_CCM) ? "AES" : "PLN",
             (unsigned int)c->last_frame.wire_len,
             (unsigned int)c->last_frame.seq_num);
    lcd_print(buf, 5);

    uint32_t lost = 0U;
    float plr = 0.0f, save = 0.0f;
    calc_client_plr(c, &lost, &plr, &save);
    int pi = (int)plr;
    int pd = abs((int)(plr * 10.0f) % 10);
    snprintf(buf, sizeof(buf), "PLR:%d.%d%% Dly:%ums",
             pi, pd,
             (unsigned int)(c->has_eval ? c->last_eval.delay_avg_ms : 0U));
    lcd_print(buf, 6);

    uint16_t pwr = c->has_eval ? c->last_eval.avg_power_mw_x10 : 0U;
    snprintf(buf, sizeof(buf), "E:%u.%umW %uuJ/p",
             (unsigned int)(pwr / 10U),
             (unsigned int)(pwr % 10U),
             (unsigned int)(c->has_eval ? c->last_eval.energy_per_pkt_uj : 0U));
    lcd_print(buf, 7);
  }

  if (sec_banner != NULL) {
    lcd_print(sec_banner, 8);
  } else if (c != NULL) {
    snprintf(buf, sizeof(buf), "SecBlk:T=%lu R=%lu",
             (unsigned long)c->sec_auth_fail,
             (unsigned long)c->sec_replay_drop);
    lcd_print(buf, 8);
  }
}

/* ============================================================================
 * BLE Mesh Publish Helpers (Server -> Client via 0xC001)
 * ============================================================================ */
static sl_status_t publish_to_clients(uint8_t opcode, const uint8_t *data, uint8_t len)
{
  if (!s_is_provisioned) {
    return SL_STATUS_INVALID_STATE;
  }
  sl_status_t sc = sl_btmesh_vendor_model_set_publication(my_model.elem_index,
                                                          my_model.vendor_id,
                                                          my_model.model_id,
                                                          opcode,
                                                          1,
                                                          len,
                                                          data);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] Server set_pub failed (op=0x%02X, sc=0x%04lX)\r\n",
            opcode, (unsigned long)sc);
    return sc;
  }
  sc = sl_btmesh_vendor_model_publish(my_model.elem_index,
                                      my_model.vendor_id,
                                      my_model.model_id);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] Server publish failed (op=0x%02X, sc=0x%04lX)\r\n",
            opcode, (unsigned long)sc);
  }
  return sc;
}

static void send_eval_ack(uint16_t seq_num, uint8_t ack_status)
{
  uint8_t payload[3];
  payload[0] = (uint8_t)(seq_num & 0xFFU);
  payload[1] = (uint8_t)((seq_num >> 8) & 0xFFU);
  payload[2] = ack_status;
  (void)publish_to_clients(OPCODE_EVAL_ACK, payload, sizeof(payload));
}

static sl_status_t send_remote_cfg(uint8_t cmd_id, int32_t val)
{
  uint8_t payload[5];
  payload[0] = cmd_id;
  payload[1] = (uint8_t)((uint32_t)val & 0xFFUL);
  payload[2] = (uint8_t)(((uint32_t)val >> 8) & 0xFFUL);
  payload[3] = (uint8_t)(((uint32_t)val >> 16) & 0xFFUL);
  payload[4] = (uint8_t)(((uint32_t)val >> 24) & 0xFFUL);
  return publish_to_clients(OPCODE_REMOTE_CFG, payload, sizeof(payload));
}

/* ============================================================================
 * 2-Way UART Command Parser (PC <-> Server <-> BLE Mesh Client)
 * ============================================================================ */
static void handle_pc_uart_line(char *raw_line)
{
  raw_line[strcspn(raw_line, "\r\n")] = '\0';
  if (raw_line[0] == '\0') return;

  char *line = raw_line;
  // Hỗ trợ cả khung có XOR checksum ($CMD*XX) lẫn lệnh trực tiếp từ terminal
  if (line[0] == '$') {
    char *star = strrchr(line + 1, '*');
    if (star == NULL) {
      send_uart_framed("ERR,BAD_FRAME");
      return;
    }
    uint8_t rx_cs = 0U;
    if (!parse_hex_byte(star + 1, &rx_cs)) {
      send_uart_framed("ERR,BAD_CHECKSUM_FMT");
      return;
    }
    *star = '\0';
    if (calc_xor_checksum(line + 1) != rx_cs) {
      send_uart_framed("ERR,BAD_CHECKSUM");
      return;
    }
    line = line + 1;
  }

  if (strcmp(line, "PING") == 0) {
    send_uart_framed("PONG,SERVER_OK,ADDR=%04X,PROV=%u",
                     (unsigned int)s_my_address,
                     (unsigned int)(s_is_provisioned ? 1U : 0U));
  } else if (strncmp(line, "SET:PERIOD=", 11) == 0) {
    int32_t v = (int32_t)strtol(line + 11, NULL, 10);
    if ((v >= 500) && (v <= 60000)) {
      (void)send_remote_cfg(CFG_CMD_SET_PERIOD, v);
      send_uart_framed("ACK,SET:PERIOD=%ld", (long)v);
    } else {
      send_uart_framed("ERR,PERIOD_RANGE(500..60000)");
    }
  } else if (strncmp(line, "SET:FILTER=", 11) == 0) {
    int32_t v = (int32_t)strtol(line + 11, NULL, 10);
    if ((v >= 0) && (v <= 3)) {
      (void)send_remote_cfg(CFG_CMD_SET_FILTER, v);
      send_uart_framed("ACK,SET:FILTER=%ld", (long)v);
    } else {
      send_uart_framed("ERR,FILTER_RANGE(0..3)");
    }
  } else if (strncmp(line, "SET:COMPRESS=", 13) == 0) {
    int32_t v = (int32_t)strtol(line + 13, NULL, 10);
    if ((v >= 0) && (v <= 2)) {
      s_btn_comp_cycle = (uint8_t)v;
      (void)send_remote_cfg(CFG_CMD_SET_COMPRESS, v);
      send_uart_framed("ACK,SET:COMPRESS=%ld", (long)v);
    } else {
      send_uart_framed("ERR,COMPRESS_RANGE(0..2)");
    }
  } else if (strncmp(line, "SET:SECURITY=", 13) == 0) {
    int32_t v = (int32_t)strtol(line + 13, NULL, 10);
    if ((v == 0) || (v == 1)) {
      (void)send_remote_cfg(CFG_CMD_SET_SECURITY, v);
      send_uart_framed("ACK,SET:SECURITY=%ld", (long)v);
    } else {
      send_uart_framed("ERR,SECURITY_RANGE(0..1)");
    }
  } else if (strncmp(line, "SET:THRESH=", 11) == 0) {
    float fv = strtof(line + 11, NULL);
    int32_t v = (int32_t)(fv * 100.0f);
    if ((v >= -2000) && (v <= 10000)) {
      (void)send_remote_cfg(CFG_CMD_SET_THRESH, v);
      send_uart_framed("ACK,SET:THRESH=%ld.%02ld",
                       (long)(v / 100), (long)abs((int)(v % 100)));
    } else {
      send_uart_framed("ERR,THRESH_RANGE(-20..100)");
    }
  } else if (strcmp(line, "GET:NOW") == 0) {
    (void)send_remote_cfg(CFG_CMD_GET_NOW, 0);
    send_uart_framed("ACK,GET:NOW");
  } else if (strcmp(line, "GET:EVAL") == 0) {
    (void)send_remote_cfg(CFG_CMD_GET_EVAL, 0);
    for (uint8_t i = 0; i < MAX_MESH_CLIENTS; i++) {
      if (s_clients[i].in_use) {
        emit_eval_frame(&s_clients[i]);
      }
    }
    send_uart_framed("ACK,GET:EVAL");
  } else if (strcmp(line, "RESET:STATS") == 0) {
    reset_all_sessions();
    (void)send_remote_cfg(CFG_CMD_RESET_STATS, 0);
    send_uart_framed("ACK,RESET:STATS");
  } else if (strcmp(line, "TEST:TAMPER") == 0) {
    (void)send_remote_cfg(CFG_CMD_TEST_TAMPER, 0);
    send_uart_framed("ACK,TEST:TAMPER");
  } else if (strcmp(line, "TEST:REPLAY") == 0) {
    (void)send_remote_cfg(CFG_CMD_TEST_REPLAY, 0);
    send_uart_framed("ACK,TEST:REPLAY");
  } else if (strcmp(line, "TEST:BADKEY") == 0) {
    (void)send_remote_cfg(CFG_CMD_TEST_BADKEY, 0);
    send_uart_framed("ACK,TEST:BADKEY");
  } else {
    send_uart_framed("ERR,UNKNOWN_CMD");
  }
}

static void poll_pc_uart(void)
{
  char ch = 0;
  size_t bytes_read = 0;
  while (sl_iostream_read(sl_iostream_vcom_handle, &ch, 1, &bytes_read) == SL_STATUS_OK) {
    if (bytes_read == 0U) break;
    if ((ch == '\n') || (ch == '\r')) {
      if (s_uart_rx_len > 0U) {
        s_uart_rx[s_uart_rx_len] = '\0';
        handle_pc_uart_line(s_uart_rx);
        s_uart_rx_len = 0U;
      }
    } else if (s_uart_rx_len < (UART_RX_LINE_MAX - 1U)) {
      s_uart_rx[s_uart_rx_len++] = ch;
    } else {
      s_uart_rx_len = 0U;
      send_uart_framed("ERR,RX_OVERFLOW");
    }
  }
}

/* ============================================================================
 * Reset & Button Callbacks
 * ============================================================================ */
static void app_reset_timer_cb(app_timer_t *handle, void *data)
{
  (void)handle;
  (void)data;
  sl_bt_system_reboot();
}

static void factory_reset(void)
{
  app_log("[SYS] Server factory reset...\r\n");
  lcd_print("Factory reset...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
  sl_btmesh_node_reset();
  (void)app_timer_start(&s_reset_timer, 150, app_reset_timer_cb, NULL, false);
}

void app_button_press_cb(uint8_t button, uint8_t duration)
{
  switch (duration) {
    case APP_BUTTON_PRESS_DURATION_SHORT:
    case APP_BUTTON_PRESS_DURATION_MEDIUM:
      sl_bt_external_signal((button == BUTTON_PRESS_BUTTON_0) ? EX_B0_PRESS : EX_B1_PRESS);
      break;
    case APP_BUTTON_PRESS_DURATION_LONG:
      sl_bt_external_signal((button == BUTTON_PRESS_BUTTON_0) ? EX_B0_LONG_PRESS : EX_B1_LONG_PRESS);
      break;
    default:
      break;
  }
}

/* ============================================================================
 * Device Name & Provisioned Node Setup
 * ============================================================================ */
static void set_device_name(bd_addr *addr)
{
  char name[NAME_BUF_LEN];
  snprintf(name, NAME_BUF_LEN, "Server %02x:%02x", addr->addr[1], addr->addr[0]);
  app_log("Device name: '%s'\r\n", name);
  (void)sl_bt_gatt_server_write_attribute_value(gattdb_device_name,
                                                0,
                                                strlen(name),
                                                (uint8_t *)name);
  lcd_print(name, SL_BTMESH_WSTK_LCD_ROW_NAME_CFG_VAL);
}

static void initialize_server_settings(void)
{
  sl_status_t sc;
  app_log("[MESH] Configuring provisioned Server node...\r\n");

  sc = sl_btmesh_test_set_relay(1, 2, 1);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] test_set_relay warn: 0x%04lX\r\n", (unsigned long)sc);
  }

  sc = sl_btmesh_test_set_nettx(1, 2);
  if (sc != SL_STATUS_OK) {
    app_log("[MESH] test_set_nettx warn: 0x%04lX\r\n", (unsigned long)sc);
  }

  uint16_t node_addr = 0;
  if (sl_btmesh_node_get_element_address(my_model.elem_index, &node_addr) == SL_STATUS_OK) {
    s_my_address = node_addr;
    app_log("[MESH] Server Unicast Address: 0x%04X\r\n", s_my_address);
  }

  s_is_provisioned = true;

  char status_buf[24];
  snprintf(status_buf, sizeof(status_buf), "Ready 0x%04X", s_my_address);
  lcd_print(status_buf, SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
  lcd_print("UART<->PC Ready", 3);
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
  memset(s_clients, 0, sizeof(s_clients));
  app_button_press_enable();

  app_log("\r\n==================================================\r\n");
  app_log(" BLE-MESH CAU 3 | VENDOR SERVER + PC UART GATEWAY\r\n");
  app_log(" AES-128-CCM | Delta Decode | PLR/Delay/Energy Eval\r\n");
  app_log("==================================================\r\n");
}

SL_WEAK void app_process_action(void)
{
  poll_pc_uart();
}

/* ============================================================================
 * Bluetooth LE Event Handler
 * ============================================================================ */
void sl_bt_on_event(struct sl_bt_msg *evt)
{
  sl_status_t sc;
  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      if ((sl_simple_button_get_state(&sl_button_btn0) == SL_SIMPLE_BUTTON_PRESSED)
          || (sl_simple_button_get_state(&sl_button_btn1) == SL_SIMPLE_BUTTON_PRESSED)) {
        factory_reset();
        break;
      }
      app_log("[MESH] Initializing Server Node...\r\n");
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

    case sl_bt_evt_system_external_signal_id: {
      uint32_t sig = evt->data.evt_system_external_signal.extsignals;
      if (sig & EX_B0_PRESS) {
        app_log("[BTN0] Requesting immediate sample & eval report...\r\n");
        (void)send_remote_cfg(CFG_CMD_GET_NOW, 0);
        (void)send_remote_cfg(CFG_CMD_GET_EVAL, 0);
      }
      if (sig & EX_B1_PRESS) {
        s_btn_comp_cycle = (uint8_t)((s_btn_comp_cycle + 1U) % 3U);
        app_log("[BTN1] Switching Client Compression -> %s\r\n",
                comp_mode_short(s_btn_comp_cycle));
        (void)send_remote_cfg(CFG_CMD_SET_COMPRESS, (int32_t)s_btn_comp_cycle);
      }
      if (sig & EX_B0_LONG_PRESS) {
        app_log("[BTN0_LONG] Triggering TAMPER attack test on Client!\r\n");
        (void)send_remote_cfg(CFG_CMD_TEST_TAMPER, 0);
      }
      if (sig & EX_B1_LONG_PRESS) {
        app_log("[BTN1_LONG] Triggering REPLAY attack test on Client!\r\n");
        (void)send_remote_cfg(CFG_CMD_TEST_REPLAY, 0);
      }
      break;
    }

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
      app_log("[MESH] Server node initialized.\r\n");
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
        initialize_server_settings();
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
      initialize_server_settings();
      break;

    case sl_btmesh_evt_node_provisioning_started_id:
      lcd_print("Provisioning...", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_node_provisioning_failed_id:
      lcd_print("Prov failed", SL_BTMESH_WSTK_LCD_ROW_STATUS_CFG_VAL);
      break;

    case sl_btmesh_evt_vendor_model_receive_id: {
      sl_btmesh_evt_vendor_model_receive_t *rx =
          (sl_btmesh_evt_vendor_model_receive_t *)&evt->data;

      switch (rx->opcode) {
        /* ----------------------------------------------------------------
         * Câu 3 Primary Data Packet: Compressed + Encrypted AHT20 Reading
         * ---------------------------------------------------------------- */
        case OPCODE_AHT20_DATA: {
          client_session_t *c = get_or_create_client(rx->source_address);
          mesh_sensor_frame_t frame;

          uint32_t cyc0 = dwt_get_cycles();
          mesh_decode_status_t st = mesh_codec_decode_sensor(&c->delta_st,
                                                             &c->replay_ctx,
                                                             rx->source_address,
                                                             rx->payload.data,
                                                             rx->payload.len,
                                                             &frame);
          uint32_t cyc1 = dwt_get_cycles();
          c->last_decrypt_us = (uint16_t)dwt_cycles_to_us(cyc1 - cyc0);

          if (st == MESH_DECODE_ERR_REPLAY) {
            c->sec_replay_drop++;
            app_log("[SEC] REPLAY ATTACK BLOCKED! src=0x%04X seq=%u (drops=%lu)\r\n",
                    rx->source_address,
                    (unsigned int)frame.seq_num,
                    (unsigned long)c->sec_replay_drop);
            send_uart_framed("MESH_SEC,REPLAY_BLOCKED,%04X,%u,%lu,%lu",
                             (unsigned int)rx->source_address,
                             (unsigned int)frame.seq_num,
                             (unsigned long)c->sec_auth_fail,
                             (unsigned long)c->sec_replay_drop);
            send_eval_ack(frame.seq_num, EVAL_ACK_REPLAY_DROP);
            update_server_lcd(c, "!REPLAY BLOCKED!");
            break;
          }

          if (st == MESH_DECODE_ERR_AUTH) {
            c->sec_auth_fail++;
            app_log("[SEC] TAMPER/BADKEY DETECTED! AES-128-CCM MIC FAIL src=0x%04X seq=%u (fails=%lu)\r\n",
                    rx->source_address,
                    (unsigned int)frame.seq_num,
                    (unsigned long)c->sec_auth_fail);
            send_uart_framed("MESH_SEC,AUTH_FAIL,%04X,%u,%lu,%lu",
                             (unsigned int)rx->source_address,
                             (unsigned int)frame.seq_num,
                             (unsigned long)c->sec_auth_fail,
                             (unsigned long)c->sec_replay_drop);
            send_eval_ack(frame.seq_num, EVAL_ACK_AUTH_FAIL);
            update_server_lcd(c, "!TAMPER BLOCKED!");
            break;
          }

          if (st == MESH_DECODE_NEED_KEYFRAME) {
            app_log("[CODEC] Missing Keyframe for src=0x%04X seq=%u -> requesting Keyframe\r\n",
                    rx->source_address, (unsigned int)frame.seq_num);
            send_eval_ack(frame.seq_num, EVAL_ACK_NEED_KEYFRAME);
            break;
          }

          if (st != MESH_DECODE_OK) {
            app_log("[CODEC] Malformed packet (len=%u)\r\n", (unsigned int)rx->payload.len);
            break;
          }

          // Update Packet Loss, Relay & Compression Statistics
          if (!c->seq_started) {
            c->seq_started = true;
            c->first_seq   = frame.seq_num;
            c->max_seq     = frame.seq_num;
          } else if ((int16_t)(frame.seq_num - c->max_seq) > 0) {
            c->max_seq = frame.seq_num;
          }

          c->rx_ok_count++;
          if (frame.sec_mode == MESH_SEC_AES_CCM) {
            c->sec_ok_count++;
          }
          uint8_t was_relayed = (rx->nonrelayed == 0U) ? 1U : 0U;
          if (was_relayed) {
            c->rx_relayed_count++;
          } else {
            c->rx_direct_count++;
          }

          c->total_wire_bytes += frame.wire_len;
          c->total_raw_bytes  += frame.raw_len;
          c->last_frame        = frame;
          c->has_frame         = true;

          // LED1 (PD03) remote temperature alert
          if (frame.valid && frame.alert) {
            GPIO_PinOutSet(ALERT_LED_PORT, ALERT_LED_PIN);
          } else {
            GPIO_PinOutClear(ALERT_LED_PORT, ALERT_LED_PIN);
          }

          // Immediately reply ACK so Client measures exact RTT/2 delay
          send_eval_ack(frame.seq_num, EVAL_ACK_OK);

          // Emit framed checksummed telemetry to PC via UART VCOM
          uint32_t lost = 0U;
          float plr = 0.0f, save = 0.0f;
          calc_client_plr(c, &lost, &plr, &save);

          int ti = 0, td = 0, hi = 0, hd = 0, pi = 0, pd = 0;
          split_2dec(frame.temperature, &ti, &td);
          split_2dec(frame.humidity, &hi, &hd);
          split_2dec(plr, &pi, &pd);

          send_uart_framed("MESH_DATA,%04X,%u,%d.%02d,%d.%02d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%lu,%lu,%d.%02d",
                           (unsigned int)rx->source_address,
                           (unsigned int)frame.seq_num,
                           ti, td,
                           hi, hd,
                           (unsigned int)(frame.valid ? 1U : 0U),
                           (unsigned int)(frame.alert ? 1U : 0U),
                           (unsigned int)frame.filter_mode,
                           (unsigned int)frame.comp_mode,
                           (unsigned int)(frame.is_delta ? 1U : 0U),
                           (unsigned int)frame.sec_mode,
                           (unsigned int)frame.wire_len,
                           (unsigned int)frame.raw_len,
                           (unsigned int)frame.mesh_segments,
                           (unsigned int)was_relayed,
                           (unsigned int)c->last_decrypt_us,
                           (unsigned long)c->rx_ok_count,
                           (unsigned long)lost,
                           pi, pd);

          update_server_lcd(c, NULL);
          break;
        }

        /* ----------------------------------------------------------------
         * Câu 3 Evaluation Report: Client Energy & Latency Telemetry
         * ---------------------------------------------------------------- */
        case OPCODE_EVAL_REPORT: {
          if (rx->payload.len < sizeof(mesh_eval_report_t)) {
            break;
          }
          client_session_t *c = get_or_create_client(rx->source_address);
          memcpy(&c->last_eval, rx->payload.data, sizeof(mesh_eval_report_t));
          c->has_eval = true;
          emit_eval_frame(c);
          update_server_lcd(c, NULL);
          break;
        }

        /* ----------------------------------------------------------------
         * Backward-compatible opcodes (Student ID / Uptime / LED)
         * ---------------------------------------------------------------- */
        case OPCODE_STUDENT_ID: {
          if (rx->payload.len >= 5U) {
            uint8_t idx = rx->payload.data[0];
            uint32_t id = (uint32_t)rx->payload.data[1]
                        | ((uint32_t)rx->payload.data[2] << 8)
                        | ((uint32_t)rx->payload.data[3] << 16)
                        | ((uint32_t)rx->payload.data[4] << 24);
            app_log("Thanh vien %u - MSSV: %lu\r\n", (unsigned int)idx, (unsigned long)id);
          }
          break;
        }

        default:
          break;
      }
      break;
    }

    default:
      break;
  }
}
