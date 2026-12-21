/***************************************************************************//**
 * @file app.c
 * @brief Application Layer - Điều phối trung tâm Đồ Án Môn Học 2026 - Câu 1
 *        trên EFR32xG21 (BRD4180B + BRD4001A, Simplicity Studio v5).
 *
 * Kiến trúc phân lớp:
 *   - drivers/i2c/         : HAL Bus I2C0 (PB00-SCL, PB01-SDA)
 *   - drivers/spi/         : HAL Bus SPI USART2 (PC00/PC01/PC02, CSB=PD02, LCD=PC03)
 *   - sensors/aht20/       : Cảm biến 1 - AHT20 (I2C) đo Nhiệt độ & Độ ẩm (non-blocking)
 *   - sensors/bmp280/      : Cảm biến 2 - BMP280 (SPI) đo Áp suất & Nhiệt độ
 *   - middleware/glib_lcd/ : Thư viện đồ họa GLIB + DMD + Memory LCD (từ spi.zip)
 *   - middleware/filter/   : 4 bộ lọc số (RAW, Moving Average, EMA, Median)
 *   - services/display/    : Dịch vụ hiển thị LCD 128x128
 *   - services/ble/        : Dịch vụ quảng bá BLE Advertisement
 *   - services/uart_cmd/   : Dịch vụ giao tiếp UART 2 chiều có checksum với PC C App
 *   - NVM3 (Flash)         : Lưu bền vững cấu hình hệ thống qua chu kỳ reset
 ******************************************************************************/
#include <string.h>
#include <math.h>
#include "em_common.h"
#include "em_cmu.h"
#include "em_gpio.h"
#include "app_assert.h"
#include "sl_component_catalog.h"
#include "sl_bluetooth.h"
#include "gatt_db.h"
#include "app_log.h"
#include "app_timer.h"

#if defined(SL_CATALOG_NVM3_PRESENT)
#include "nvm3_default.h"
#endif

#include "app.h"
#include "drivers/i2c/i2c_bus.h"
#include "sensors/aht20/aht20.h"
#include "sensors/bmp280/bmp280.h"
#include "middleware/filter/sensor_filter.h"
#include "services/display/app_lcd.h"
#include "services/ble/custom_adv.h"
#include "services/uart_cmd/pc_uart_protocol.h"

// LED1 (PD03) dùng báo động khi nhiệt độ vượt ngưỡng cấu hình từ PC
#define ALERT_LED_PORT          gpioPortD
#define ALERT_LED_PIN           3

// Thời gian chuyển đổi ADC nội của AHT20 sau khi gửi lệnh trigger (non-blocking)
#define AHT20_CONV_DELAY_MS     85U

// Khóa NVM3 vùng người dùng (0x00000..0x0FFFF) lưu cấu hình qua reset
#define APP_NVM3_KEY_CONFIG     0x0001U
#define APP_NVM3_CONFIG_MAGIC   0x44413236UL  // "DA26"
#define APP_NVM3_CONFIG_VERSION 2U

typedef struct {
  uint32_t        magic;
  uint16_t        version;
  uint16_t        reserved;
  system_config_t cfg;
  uint8_t         checksum;
} app_nvm_config_t;

// Cấu hình mặc định của hệ thống (tối ưu cho Câu 1 + định vị BLE Câu 2)
static const system_config_t k_default_config = {
  .sample_period_ms    = 1000,
  .ble_adv_interval_ms = 100,
  .filter_mode         = FILTER_MODE_MOVING_AVG,
  .sensor_mask         = SENSOR_MASK_ALL,
  .stream_uart_enable  = true,
  .temp_alert_thresh   = 35.0f,
  .device_name         = "Nhom9_Node3"
};

static system_config_t s_config;

static CustomAdv_t  s_adv_data;
static uint8_t      s_adv_handle = 0xFFU;
static app_timer_t  s_sensor_timer;
static app_timer_t  s_aht_conv_timer;

static aht20_data_t  s_aht_raw, s_aht_filtered;
static bmp280_data_t s_bmp_raw, s_bmp_filtered;
static uint32_t      s_sample_counter = 0;

// Cờ điều phối máy trạng thái lấy mẫu non-blocking (không chặn vòng lặp chính)
static volatile bool s_sample_due      = false;
static volatile bool s_aht_conv_done   = false;
static bool          s_aht_waiting     = false;
static bool          s_aht_triggered   = false;
static bool          s_force_uart_send = false;

static void sensor_timer_cb(app_timer_t *timer, void *data);
static void aht_conv_timer_cb(app_timer_t *timer, void *data);

/**************************************************************************//**
 * @brief Tính XOR checksum cho cấu trúc cấu hình lưu trên Flash NVM3
 *****************************************************************************/
static uint8_t calc_bytes_xor(const uint8_t *buf, size_t len)
{
  uint8_t cs = 0x5AU;
  for (size_t i = 0; i < len; i++) {
    cs ^= buf[i];
  }
  return cs;
}

static bool config_is_valid(const system_config_t *cfg)
{
  if (cfg == NULL) return false;
  if ((cfg->sample_period_ms < 200U) || (cfg->sample_period_ms > 60000U)) return false;
  if ((cfg->ble_adv_interval_ms < 20U) || (cfg->ble_adv_interval_ms > 10240U)) return false;
  if (cfg->filter_mode > FILTER_MODE_MEDIAN) return false;
  if ((cfg->sensor_mask < 1U) || (cfg->sensor_mask > SENSOR_MASK_ALL)) return false;
  if (!((cfg->temp_alert_thresh >= -20.0f) && (cfg->temp_alert_thresh <= 100.0f))) return false;
  size_t nlen = 0U;
  while ((nlen <= BLE_DEVICE_NAME_MAX) && (cfg->device_name[nlen] != '\0')) {
    nlen++;
  }
  if ((nlen == 0U) || (nlen > BLE_DEVICE_NAME_MAX)) return false;
  return true;
}

static void app_config_save_nvm(void)
{
#if defined(SL_CATALOG_NVM3_PRESENT)
  app_nvm_config_t blob;
  memset(&blob, 0, sizeof(blob));
  blob.magic    = APP_NVM3_CONFIG_MAGIC;
  blob.version  = APP_NVM3_CONFIG_VERSION;
  blob.cfg      = s_config;
  blob.checksum = calc_bytes_xor((const uint8_t *)&blob.cfg, sizeof(blob.cfg));

  Ecode_t err = nvm3_writeData(nvm3_defaultHandle,
                               APP_NVM3_KEY_CONFIG,
                               &blob,
                               sizeof(blob));
  if (err != ECODE_NVM3_OK) {
    app_log("[NVM3] Save config failed (err=0x%08lX)\r\n", (unsigned long)err);
  } else if (nvm3_repackNeeded(nvm3_defaultHandle)) {
    (void)nvm3_repack(nvm3_defaultHandle);
  }
#endif
}

static void app_config_load_nvm(void)
{
  s_config = k_default_config;

#if defined(SL_CATALOG_NVM3_PRESENT)
  app_nvm_config_t blob;
  memset(&blob, 0, sizeof(blob));

  Ecode_t err = nvm3_readData(nvm3_defaultHandle,
                              APP_NVM3_KEY_CONFIG,
                              &blob,
                              sizeof(blob));
  if (err == ECODE_NVM3_OK) {
    uint8_t expect_cs = calc_bytes_xor((const uint8_t *)&blob.cfg, sizeof(blob.cfg));
    blob.cfg.device_name[BLE_DEVICE_NAME_MAX] = '\0';

    if ((blob.magic == APP_NVM3_CONFIG_MAGIC)
        && (blob.version == APP_NVM3_CONFIG_VERSION)
        && (blob.checksum == expect_cs)
        && config_is_valid(&blob.cfg)) {
      s_config = blob.cfg;
      app_log("[NVM3] Restored saved config (Period=%lu ms, BLE=%lu ms, Name=%s)\r\n",
              (unsigned long)s_config.sample_period_ms,
              (unsigned long)s_config.ble_adv_interval_ms,
              s_config.device_name);
      return;
    }
  }

  app_log("[NVM3] Using default config and saving to Flash.\r\n");
  app_config_save_nvm();
#endif
}

/**************************************************************************//**
 * @brief Cập nhật gói tin quảng bá BLE theo mask hiện tại
 *****************************************************************************/
static void refresh_ble_advertisement(void)
{
  int16_t  ble_aht_t = (s_aht_filtered.valid && (s_config.sensor_mask & SENSOR_MASK_AHT_TEMP))  ? s_aht_filtered.temp_x100     : 0;
  uint16_t ble_aht_h = (s_aht_filtered.valid && (s_config.sensor_mask & SENSOR_MASK_AHT_HUM))   ? s_aht_filtered.hum_x100      : 0;
  uint16_t ble_bmp_p = (s_bmp_filtered.valid && (s_config.sensor_mask & SENSOR_MASK_BMP_PRESS)) ? s_bmp_filtered.press_hpa_x10 : 0;
  int16_t  ble_bmp_t = (s_bmp_filtered.valid && (s_config.sensor_mask & SENSOR_MASK_BMP_TEMP))  ? s_bmp_filtered.temp_x100     : 0;

  update_adv_data(&s_adv_data,
                  s_adv_handle,
                  ble_aht_t,
                  ble_aht_h,
                  ble_bmp_p,
                  ble_bmp_t);
}

/**************************************************************************//**
 * @brief Giai đoạn 2 của chu kỳ lấy mẫu (sau khi AHT20 chuyển đổi xong):
 *        Fetch AHT20 + Đọc BMP280 -> Lọc -> LED -> LCD -> BLE -> UART PC.
 *****************************************************************************/
static void finish_sample_and_publish(bool aht_ready_to_fetch, bool force_uart_send)
{
  s_sample_counter++;

  // 1. Lấy kết quả cảm biến 1: AHT20 (I2C)
#if (AHT20_SIM_MODE == 2)
  (void)aht_ready_to_fetch;
  sl_status_t sc_aht = SL_STATUS_FAIL;
#else
  sl_status_t sc_aht = aht_ready_to_fetch ? aht20_fetch(&s_aht_raw) : SL_STATUS_FAIL;
#endif
  if (sc_aht != SL_STATUS_OK) {
#if (AHT20_SIM_MODE >= 1)
    float phase = (float)s_sample_counter * 0.25f;
    s_aht_raw.temperature = 28.40f + 0.55f * sinf(phase);
    s_aht_raw.humidity    = 65.20f + 1.80f * cosf(phase * 0.8f);
    s_aht_raw.temp_x100   = (int16_t)(s_aht_raw.temperature * 100.0f);
    s_aht_raw.hum_x100    = (uint16_t)(s_aht_raw.humidity * 100.0f);
    s_aht_raw.valid       = true;
#else
    memset(&s_aht_raw, 0, sizeof(s_aht_raw));
    s_aht_raw.valid = false;
#endif
  }

  // 2. Đọc cảm biến 2: BMP280 qua chuẩn giao tiếp SPI (switch theo BMP280_SIM_MODE trong app.h)
#if (BMP280_SIM_MODE == 2)
  sl_status_t sc_bmp = SL_STATUS_FAIL;
#else
  sl_status_t sc_bmp = bmp280_read(&s_bmp_raw);
#endif
  if (sc_bmp != SL_STATUS_OK) {
#if (BMP280_SIM_MODE >= 1)
    float phase = (float)s_sample_counter * 0.20f;
    s_bmp_raw.temperature   = 28.55f + 0.45f * sinf(phase + 0.3f);
    s_bmp_raw.pressure_hpa  = 1012.80f + 0.35f * cosf(phase * 0.6f);
    s_bmp_raw.pressure_pa   = s_bmp_raw.pressure_hpa * 100.0f;
    s_bmp_raw.altitude_m    = 44330.0f * (1.0f - powf(s_bmp_raw.pressure_hpa / 1013.25f, 0.19029495f));
    s_bmp_raw.temp_x100     = (int16_t)(s_bmp_raw.temperature * 100.0f);
    s_bmp_raw.press_hpa_x10 = (uint16_t)(s_bmp_raw.pressure_hpa * 10.0f);
    s_bmp_raw.chip_id       = BMP280_CHIP_ID_VAL;
    s_bmp_raw.valid         = true;
#else
    memset(&s_bmp_raw, 0, sizeof(s_bmp_raw));
    s_bmp_raw.valid = false;
#endif
  }

  // 3. Áp dụng thuật toán lọc số đã chọn (chỉ lọc cảm biến đang kết nối)
  sensor_filter_apply(s_config.filter_mode,
                      &s_aht_raw,
                      &s_bmp_raw,
                      &s_aht_filtered,
                      &s_bmp_filtered);

  // 4. Điều khiển LED1 (PD03) cảnh báo vượt ngưỡng nhiệt độ (chỉ báo khi AHT20 đọc thật)
  if (s_aht_filtered.valid && (s_aht_filtered.temperature >= s_config.temp_alert_thresh)) {
    GPIO_PinOutSet(ALERT_LED_PORT, ALERT_LED_PIN);
  } else {
    GPIO_PinOutClear(ALERT_LED_PORT, ALERT_LED_PIN);
  }

  // 5. Cập nhật màn hình Memory LCD-TFT 128x128
  app_lcd_update(&s_config, &s_aht_filtered, &s_bmp_filtered, s_sample_counter);

  // 6. Cập nhật gói tin quảng bá BLE
  refresh_ble_advertisement();

  // 7. Gửi dữ liệu lên PC qua UART VCOM (đóng khung có XOR checksum + 8 byte BLE payload)
  if (s_config.stream_uart_enable || force_uart_send) {
    pc_uart_send_data_frame(s_sample_counter,
                            &s_config,
                            &s_aht_filtered,
                            &s_bmp_filtered,
                            &s_adv_data.aht_temp_LO);
  }
}

/**************************************************************************//**
 * @brief Bắt đầu 1 chu kỳ lấy mẫu non-blocking (không delay 80ms chặn CPU)
 *****************************************************************************/
static void start_sample_cycle(void)
{
#if (AHT20_SIM_MODE == 2)
  bool force_send = s_force_uart_send;
  s_force_uart_send = false;
  finish_sample_and_publish(false, force_send);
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
      bool force_send = s_force_uart_send;
      s_force_uart_send = false;
      finish_sample_and_publish(false, force_send);
    }
  } else {
    s_aht_waiting   = false;
    s_aht_triggered = false;
    bool force_send = s_force_uart_send;
    s_force_uart_send = false;
    finish_sample_and_publish(false, force_send);
  }
#endif
}

/**************************************************************************//**
 * @brief Callback xử lý khi nhận được lệnh cấu hình mới từ PC qua UART
 *****************************************************************************/
static void on_pc_uart_command(pc_cmd_event_t evt)
{
  switch (evt) {
    case PC_CMD_EVT_PERIOD_CHANGED:
      app_config_save_nvm();
      (void)app_timer_stop(&s_sensor_timer);
      app_assert_status(app_timer_start(&s_sensor_timer,
                                        s_config.sample_period_ms,
                                        sensor_timer_cb,
                                        NULL,
                                        true));
      app_lcd_update(&s_config, &s_aht_filtered, &s_bmp_filtered, s_sample_counter);
      break;

    case PC_CMD_EVT_BLE_INT_CHANGED:
      app_config_save_nvm();
      if (s_adv_handle != 0xFFU) {
        // Dừng -> cập nhật timing -> chạy lại quảng bá để chu kỳ mới có hiệu lực ngay
        start_adv(&s_adv_data, s_adv_handle, s_config.ble_adv_interval_ms);
      }
      app_lcd_update(&s_config, &s_aht_filtered, &s_bmp_filtered, s_sample_counter);
      break;

    case PC_CMD_EVT_NAME_CHANGED:
      app_config_save_nvm();
      fill_adv_packet(&s_adv_data,
                      FLAG,
                      COMPANY_ID,
                      s_aht_filtered.temp_x100,
                      s_aht_filtered.hum_x100,
                      s_bmp_filtered.press_hpa_x10,
                      s_bmp_filtered.temp_x100,
                      s_config.device_name);
      refresh_ble_advertisement();
      app_lcd_update(&s_config, &s_aht_filtered, &s_bmp_filtered, s_sample_counter);
      break;

    case PC_CMD_EVT_FILTER_CHANGED:
    case PC_CMD_EVT_MASK_CHANGED:
    case PC_CMD_EVT_THRESH_CHANGED:
      app_config_save_nvm();
      refresh_ble_advertisement();
      app_lcd_update(&s_config, &s_aht_filtered, &s_bmp_filtered, s_sample_counter);
      break;

    case PC_CMD_EVT_STREAM_CHANGED:
      app_config_save_nvm();
      break;

    case PC_CMD_EVT_RESET_CFG:
      s_config = k_default_config;
      app_config_save_nvm();
      sensor_filter_reset();
      (void)app_timer_stop(&s_sensor_timer);
      app_assert_status(app_timer_start(&s_sensor_timer,
                                        s_config.sample_period_ms,
                                        sensor_timer_cb,
                                        NULL,
                                        true));
      if (s_adv_handle != 0xFFU) {
        fill_adv_packet(&s_adv_data,
                        FLAG,
                        COMPANY_ID,
                        s_aht_filtered.temp_x100,
                        s_aht_filtered.hum_x100,
                        s_bmp_filtered.press_hpa_x10,
                        s_bmp_filtered.temp_x100,
                        s_config.device_name);
        start_adv(&s_adv_data, s_adv_handle, s_config.ble_adv_interval_ms);
      }
      app_lcd_update(&s_config, &s_aht_filtered, &s_bmp_filtered, s_sample_counter);
      break;

    case PC_CMD_EVT_GET_NOW:
      s_force_uart_send = true;
      s_sample_due      = true;
      break;

    default:
      break;
  }
}

static void sensor_timer_cb(app_timer_t *timer, void *data)
{
  (void)timer;
  (void)data;
  s_sample_due = true;
}

static void aht_conv_timer_cb(app_timer_t *timer, void *data)
{
  (void)timer;
  (void)data;
  s_aht_conv_done = true;
}

/**************************************************************************//**
 * Application Init.
 *****************************************************************************/
SL_WEAK void app_init(void)
{
  CMU_ClockEnable(cmuClock_GPIO, true);
  GPIO_PinModeSet(ALERT_LED_PORT, ALERT_LED_PIN, gpioModePushPull, 0);

  app_log("\r\n==================================================\r\n");
  app_log(" DO AN 2026 - CAU 1 | EFR32xG21 (bt_soc_empty)\r\n");
  app_log(" Sensor 1: AHT20 (I2C0) | Sensor 2: BMP280 (SPI)\r\n");
  app_log("==================================================\r\n");

  // Khôi phục cấu hình bền vững từ Flash NVM3 (nếu có)
  app_config_load_nvm();

  sensor_filter_reset();
  pc_uart_init(&s_config, on_pc_uart_command);

  // Khởi tạo màn hình Memory LCD-TFT 128x128 trước
  app_lcd_init();

  // Quét địa chỉ I2C và khởi tạo cảm biến (bỏ qua nếu đang ép giả lập mode 2)
#if (AHT20_SIM_MODE != 2)
  i2c_bus_scan();
  (void)aht20_init();
#endif
#if (BMP280_SIM_MODE != 2)
  (void)bmp280_init();
#endif
}

/**************************************************************************//**
 * Application Process Action (được gọi trong vòng lặp chính main.c).
 *****************************************************************************/
SL_WEAK void app_process_action(void)
{
  // Luôn ưu tiên xử lý lệnh UART từ PC (non-blocking)
  pc_uart_poll();

  if (s_aht_conv_done) {
    s_aht_conv_done = false;
    s_aht_waiting   = false;
    bool aht_ok     = s_aht_triggered;
    bool force_send = s_force_uart_send;
    s_aht_triggered   = false;
    s_force_uart_send = false;
    finish_sample_and_publish(aht_ok, force_send);
  } else if (s_sample_due && !s_aht_waiting) {
    s_sample_due = false;
    start_sample_cycle();
  }
}

/**************************************************************************//**
 * Bluetooth stack event handler.
 *****************************************************************************/
void sl_bt_on_event(sl_bt_msg_t *evt)
{
  sl_status_t sc;
  bd_addr address;
  uint8_t address_type;
  uint8_t system_id[8];

  switch (SL_BT_MSG_ID(evt->header)) {
    case sl_bt_evt_system_boot_id:
      sc = sl_bt_system_get_identity_address(&address, &address_type);
      app_assert_status(sc);

      system_id[0] = address.addr[5];
      system_id[1] = address.addr[4];
      system_id[2] = address.addr[3];
      system_id[3] = 0xFF;
      system_id[4] = 0xFE;
      system_id[5] = address.addr[2];
      system_id[6] = address.addr[1];
      system_id[7] = address.addr[0];

      sc = sl_bt_gatt_server_write_attribute_value(gattdb_system_id,
                                                   0,
                                                   sizeof(system_id),
                                                   system_id);
      app_assert_status(sc);

      // 1. Tạo advertising set
      sc = sl_bt_advertiser_create_set(&s_adv_handle);
      app_assert_status(sc);

      // 2. Sử dụng cả 3 kênh quảng bá 37, 38, 39
      sc = sl_bt_advertiser_set_channel_map(s_adv_handle, 7);
      app_assert_status(sc);

      // 3. Đóng gói bản tin quảng bá ban đầu và phát quảng bá BLE
      fill_adv_packet(&s_adv_data,
                      FLAG,
                      COMPANY_ID,
                      s_aht_filtered.temp_x100,
                      s_aht_filtered.hum_x100,
                      s_bmp_filtered.press_hpa_x10,
                      s_bmp_filtered.temp_x100,
                      s_config.device_name);

      start_adv(&s_adv_data, s_adv_handle, s_config.ble_adv_interval_ms);
      app_log("[BLE] Advertising started (Name: %s, Interval: %lu ms)\r\n",
              s_config.device_name,
              (unsigned long)s_config.ble_adv_interval_ms);

      // Đồng bộ khung cấu hình ban đầu lên PC ngay khi boot
      pc_uart_send_config_frame(&s_config);

      // 4. Kích hoạt chu kỳ đo đầu tiên và khởi động timer lấy mẫu định kỳ
      s_force_uart_send = true;
      s_sample_due      = true;

      sc = app_timer_start(&s_sensor_timer,
                           s_config.sample_period_ms,
                           sensor_timer_cb,
                           NULL,
                           true);
      app_assert_status(sc);
      break;

    case sl_bt_evt_connection_opened_id:
      break;

    case sl_bt_evt_connection_closed_id:
      start_adv(&s_adv_data, s_adv_handle, s_config.ble_adv_interval_ms);
      break;

    default:
      break;
  }
}
