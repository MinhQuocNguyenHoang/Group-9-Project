/***************************************************************************//**
 * @file pc_uart_protocol.c
 * @brief Triển khai giao thức UART VCOM 2 chiều có đóng khung & XOR checksum
 *        ($<BODY>*<XX>\r\n) giữa EFR32xG21 và ứng dụng C trên PC.
 ******************************************************************************/
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "services/uart_cmd/pc_uart_protocol.h"
#include "drivers/i2c/i2c_bus.h"
#include "drivers/spi/spi_bus.h"
#include "sl_iostream.h"
#include "sl_iostream_init_usart_instances.h"
#include "app_log.h"

#define PC_UART_RX_LINE_MAX     160
#define PC_UART_TX_BODY_MAX     192

static system_config_t  *s_cfg = NULL;
static pc_cmd_callback_t s_cb  = NULL;
static char              s_rx_line[PC_UART_RX_LINE_MAX];
static uint16_t          s_rx_len = 0;

static void split_2dec(float val, int *ip, int *dp)
{
  int scaled = (int)(val * 100.0f);
  *ip = scaled / 100;
  *dp = abs(scaled % 100);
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
  if ((hi < 0) || (lo < 0)) {
    return false;
  }
  *out = (uint8_t)((hi << 4) | lo);
  return true;
}

uint8_t pc_uart_calc_checksum(const char *body)
{
  uint8_t cs = 0U;
  if (body == NULL) {
    return 0U;
  }
  for (size_t i = 0; body[i] != '\0'; i++) {
    cs ^= (uint8_t)body[i];
  }
  return cs;
}

static void send_framed(const char *fmt, ...)
{
  char body[PC_UART_TX_BODY_MAX];
  va_list ap;
  va_start(ap, fmt);
  (void)vsnprintf(body, sizeof(body), fmt, ap);
  va_end(ap);

  uint8_t cs = pc_uart_calc_checksum(body);
  app_log("$%s*%02X\r\n", body, (unsigned int)cs);
}

void pc_uart_init(system_config_t *cfg, pc_cmd_callback_t cb)
{
  s_cfg    = cfg;
  s_cb     = cb;
  s_rx_len = 0;
  memset(s_rx_line, 0, sizeof(s_rx_line));
}

void pc_uart_send_config_frame(const system_config_t *cfg)
{
  if (cfg == NULL) return;
  int th_i = 0, th_d = 0;
  split_2dec(cfg->temp_alert_thresh, &th_i, &th_d);

  send_framed("CFG,PERIOD=%lu,BLE_INT=%lu,FILTER=%u,MASK=%u,STREAM=%u,THRESH=%d.%02d,NAME=%s",
              (unsigned long)cfg->sample_period_ms,
              (unsigned long)cfg->ble_adv_interval_ms,
              (unsigned int)cfg->filter_mode,
              (unsigned int)cfg->sensor_mask,
              (unsigned int)(cfg->stream_uart_enable ? 1U : 0U),
              th_i, th_d,
              cfg->device_name);
}

void pc_uart_send_data_frame(uint32_t sample_id,
                             const system_config_t *cfg,
                             const aht20_data_t *aht,
                             const bmp280_data_t *bmp,
                             const uint8_t *ble_payload)
{
  if ((cfg == NULL) || (aht == NULL) || (bmp == NULL)) {
    return;
  }

  int at_i = 0, at_d = 0;
  int ah_i = 0, ah_d = 0;
  int bp_i = 0, bp_d = 0;
  int bt_i = 0, bt_d = 0;
  int ba_i = 0, ba_d = 0;

  if (aht->valid && (cfg->sensor_mask & SENSOR_MASK_AHT_TEMP))  split_2dec(aht->temperature,  &at_i, &at_d);
  if (aht->valid && (cfg->sensor_mask & SENSOR_MASK_AHT_HUM))   split_2dec(aht->humidity,     &ah_i, &ah_d);
  if (bmp->valid && (cfg->sensor_mask & SENSOR_MASK_BMP_PRESS)) split_2dec(bmp->pressure_hpa, &bp_i, &bp_d);
  if (bmp->valid && (cfg->sensor_mask & SENSOR_MASK_BMP_TEMP))  split_2dec(bmp->temperature,  &bt_i, &bt_d);
  if (bmp->valid) split_2dec(bmp->altitude_m, &ba_i, &ba_d);

  int alert  = (aht->valid && (aht->temperature >= cfg->temp_alert_thresh)) ? 1 : 0;
  int aht_ok = aht->valid ? 1 : 0;
  int bmp_ok = bmp->valid ? 1 : 0;

  uint8_t payload[PC_UART_BLE_PAYLOAD_LEN];
  if (ble_payload != NULL) {
    memcpy(payload, ble_payload, PC_UART_BLE_PAYLOAD_LEN);
  } else {
    int16_t  ble_aht_t = (aht->valid && (cfg->sensor_mask & SENSOR_MASK_AHT_TEMP))  ? aht->temp_x100     : 0;
    uint16_t ble_aht_h = (aht->valid && (cfg->sensor_mask & SENSOR_MASK_AHT_HUM))   ? aht->hum_x100      : 0;
    uint16_t ble_bmp_p = (bmp->valid && (cfg->sensor_mask & SENSOR_MASK_BMP_PRESS)) ? bmp->press_hpa_x10 : 0;
    int16_t  ble_bmp_t = (bmp->valid && (cfg->sensor_mask & SENSOR_MASK_BMP_TEMP))  ? bmp->temp_x100     : 0;

    payload[0] = (uint8_t)((uint16_t)ble_aht_t & 0xFFU);
    payload[1] = (uint8_t)(((uint16_t)ble_aht_t >> 8) & 0xFFU);
    payload[2] = (uint8_t)(ble_aht_h & 0xFFU);
    payload[3] = (uint8_t)((ble_aht_h >> 8) & 0xFFU);
    payload[4] = (uint8_t)(ble_bmp_p & 0xFFU);
    payload[5] = (uint8_t)((ble_bmp_p >> 8) & 0xFFU);
    payload[6] = (uint8_t)((uint16_t)ble_bmp_t & 0xFFU);
    payload[7] = (uint8_t)(((uint16_t)ble_bmp_t >> 8) & 0xFFU);
  }

  char payload_hex[PC_UART_BLE_PAYLOAD_LEN * 2U + 1U];
  snprintf(payload_hex, sizeof(payload_hex),
           "%02X%02X%02X%02X%02X%02X%02X%02X",
           (unsigned int)payload[0], (unsigned int)payload[1],
           (unsigned int)payload[2], (unsigned int)payload[3],
           (unsigned int)payload[4], (unsigned int)payload[5],
           (unsigned int)payload[6], (unsigned int)payload[7]);

  send_framed("DATA,%lu,%d.%02d,%d.%02d,%d.%02d,%d.%02d,%d.%02d,%lu,%lu,%u,%u,%d,%d,%d,%s",
              (unsigned long)sample_id,
              at_i, at_d,
              ah_i, ah_d,
              bp_i, bp_d,
              bt_i, bt_d,
              ba_i, ba_d,
              (unsigned long)cfg->sample_period_ms,
              (unsigned long)cfg->ble_adv_interval_ms,
              (unsigned int)cfg->filter_mode,
              (unsigned int)cfg->sensor_mask,
              alert,
              aht_ok,
              bmp_ok,
              payload_hex);
}

static void handle_command_line(char *raw_line)
{
  if (s_cfg == NULL) return;

  raw_line[strcspn(raw_line, "\r\n")] = '\0';
  if (strlen(raw_line) == 0U) return;

  char *line = raw_line;

  // Nếu bản tin được đóng khung dạng $<CMD>*<XX> -> bắt buộc kiểm tra XOR checksum
  if (line[0] == '$') {
    char *star = strrchr(line + 1, '*');
    if (star == NULL) {
      send_framed("ERR,BAD_FRAME");
      return;
    }
    uint8_t rx_cs = 0U;
    if (!parse_hex_byte(star + 1, &rx_cs)) {
      send_framed("ERR,BAD_CHECKSUM_FMT");
      return;
    }
    *star = '\0';
    uint8_t calc_cs = pc_uart_calc_checksum(line + 1);
    if (calc_cs != rx_cs) {
      send_framed("ERR,BAD_CHECKSUM");
      return;
    }
    line = line + 1;
  }

  if (strncmp(line, "SET:PERIOD=", 11) == 0) {
    char *endp = NULL;
    uint32_t v = (uint32_t)strtoul(line + 11, &endp, 10);
    if ((endp != (line + 11)) && (*endp == '\0') && (v >= 200U) && (v <= 60000U)) {
      s_cfg->sample_period_ms = v;
      send_framed("ACK,SET:PERIOD=%lu", (unsigned long)v);
      if (s_cb) s_cb(PC_CMD_EVT_PERIOD_CHANGED);
    } else {
      send_framed("ERR,PERIOD_RANGE(200..60000)");
    }
  } else if (strncmp(line, "SET:BLE_INT=", 12) == 0) {
    char *endp = NULL;
    uint32_t v = (uint32_t)strtoul(line + 12, &endp, 10);
    if ((endp != (line + 12)) && (*endp == '\0') && (v >= 20U) && (v <= 10240U)) {
      s_cfg->ble_adv_interval_ms = v;
      send_framed("ACK,SET:BLE_INT=%lu", (unsigned long)v);
      if (s_cb) s_cb(PC_CMD_EVT_BLE_INT_CHANGED);
    } else {
      send_framed("ERR,BLE_INT_RANGE(20..10240)");
    }
  } else if (strncmp(line, "SET:FILTER=", 11) == 0) {
    char *endp = NULL;
    long v = strtol(line + 11, &endp, 10);
    if ((endp != (line + 11)) && (*endp == '\0') && (v >= 0L) && (v <= 3L)) {
      s_cfg->filter_mode = (uint8_t)v;
      send_framed("ACK,SET:FILTER=%u", (unsigned int)s_cfg->filter_mode);
      if (s_cb) s_cb(PC_CMD_EVT_FILTER_CHANGED);
    } else {
      send_framed("ERR,FILTER_RANGE(0..3)");
    }
  } else if (strncmp(line, "SET:MASK=", 9) == 0) {
    char *endp = NULL;
    long v = strtol(line + 9, &endp, 10);
    if ((endp != (line + 9)) && (*endp == '\0') && (v >= 1L) && (v <= 15L)) {
      s_cfg->sensor_mask = (uint8_t)v;
      send_framed("ACK,SET:MASK=%u", (unsigned int)s_cfg->sensor_mask);
      if (s_cb) s_cb(PC_CMD_EVT_MASK_CHANGED);
    } else {
      send_framed("ERR,MASK_RANGE(1..15)");
    }
  } else if (strncmp(line, "SET:STREAM=", 11) == 0) {
    char *endp = NULL;
    long v = strtol(line + 11, &endp, 10);
    if ((endp != (line + 11)) && (*endp == '\0') && ((v == 0L) || (v == 1L))) {
      s_cfg->stream_uart_enable = (v != 0L);
      send_framed("ACK,SET:STREAM=%u", s_cfg->stream_uart_enable ? 1U : 0U);
      if (s_cb) s_cb(PC_CMD_EVT_STREAM_CHANGED);
    } else {
      send_framed("ERR,STREAM_RANGE(0..1)");
    }
  } else if (strncmp(line, "SET:THRESH=", 11) == 0) {
    char *endp = NULL;
    float v = strtof(line + 11, &endp);
    if ((endp != (line + 11)) && (*endp == '\0') && (v >= -20.0f) && (v <= 100.0f)) {
      s_cfg->temp_alert_thresh = v;
      int ti = 0, td = 0;
      split_2dec(v, &ti, &td);
      send_framed("ACK,SET:THRESH=%d.%02d", ti, td);
      if (s_cb) s_cb(PC_CMD_EVT_THRESH_CHANGED);
    } else {
      send_framed("ERR,THRESH_RANGE(-20..100)");
    }
  } else if (strncmp(line, "SET:NAME=", 9) == 0) {
    const char *nm = line + 9;
    size_t nlen = strlen(nm);
    bool valid_chars = (nlen > 0U) && (nlen <= BLE_DEVICE_NAME_MAX);
    for (size_t i = 0; valid_chars && (i < nlen); i++) {
      if ((nm[i] == ',') || (nm[i] == '*') || (nm[i] == '$') || (nm[i] < 0x20) || (nm[i] > 0x7E)) {
        valid_chars = false;
      }
    }
    if (valid_chars) {
      memset(s_cfg->device_name, 0, sizeof(s_cfg->device_name));
      memcpy(s_cfg->device_name, nm, nlen);
      send_framed("ACK,SET:NAME=%s", s_cfg->device_name);
      if (s_cb) s_cb(PC_CMD_EVT_NAME_CHANGED);
    } else {
      send_framed("ERR,NAME_INVALID(1..14)");
    }
  } else if (strcmp(line, "GET:NOW") == 0) {
    send_framed("ACK,GET:NOW");
    if (s_cb) s_cb(PC_CMD_EVT_GET_NOW);
  } else if (strcmp(line, "GET:CFG") == 0) {
    pc_uart_send_config_frame(s_cfg);
  } else if (strcmp(line, "RESET:CFG") == 0) {
    if (s_cb) s_cb(PC_CMD_EVT_RESET_CFG);
    send_framed("ACK,RESET:CFG");
    pc_uart_send_config_frame(s_cfg);
  } else if (strcmp(line, "PING") == 0) {
    send_framed("PONG,OK");
  } else if (strcmp(line, "SCAN:I2C") == 0) {
    send_framed("ACK,SCAN:I2C");
    i2c_bus_scan();
  } else if (strcmp(line, "TEST:SPI") == 0) {
    send_framed("ACK,TEST:SPI");
    spi_bus_run_diagnostic();
  } else {
    send_framed("ERR,UNKNOWN_CMD");
  }
}

void pc_uart_poll(void)
{
  char ch = 0;
  size_t bytes_read = 0;

  // Đọc non-blocking toàn bộ các byte có sẵn trong RX DMA ring-buffer của VCOM
  while (sl_iostream_read(sl_iostream_vcom_handle, &ch, 1, &bytes_read) == SL_STATUS_OK) {
    if (bytes_read == 0U) {
      break;
    }
    if ((ch == '\n') || (ch == '\r')) {
      if (s_rx_len > 0U) {
        s_rx_line[s_rx_len] = '\0';
        handle_command_line(s_rx_line);
        s_rx_len = 0;
      }
    } else if (s_rx_len < (PC_UART_RX_LINE_MAX - 1U)) {
      s_rx_line[s_rx_len++] = ch;
    } else {
      s_rx_len = 0; // Tràn bộ đệm -> reset an toàn và báo lỗi khung
      send_framed("ERR,RX_OVERFLOW");
    }
  }
}
