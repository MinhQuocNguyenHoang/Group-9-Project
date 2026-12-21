/***************************************************************************//**
 * @file app.h
 * @brief Application Layer Header - Định nghĩa cấu hình toàn hệ thống cho
 *        Đồ Án Môn Học 2026 - Câu 1 trên EFR32xG21 (bt_soc_empty).
 ******************************************************************************/
#ifndef APP_H
#define APP_H

#include <stdint.h>
#include <stdbool.h>

/* ============================================================================
 * MACRO CHUYỂN CHẾ ĐỘ CẢM BIẾN THẬT / GIẢ LẬP (Chỉnh 0 / 1 / 2 rồi Build lại)
 *   0 : Chỉ dùng cảm biến THẬT (chưa nối / hỏng -> hiện NO CONN, không giả lập)
 *   1 : Ưu tiên cảm biến THẬT, tự động chuyển sang GIẢ LẬP nếu đọc lỗi
 *   2 : Chạy GIẢ LẬP hoàn toàn (bỏ qua đọc phần cứng I2C/SPI)
 * ============================================================================ */
#define AHT20_SIM_MODE          1   // Cảm biến 1: AHT20 (I2C)
#define BMP280_SIM_MODE         1   // Cảm biến 2: BMP280 (SPI)

// Bitmask lựa chọn thông số cảm biến cần lấy/hiển thị/quảng bá
#define SENSOR_MASK_AHT_TEMP    (1U << 0) // Bit 0: Nhiệt độ AHT20 (I2C)
#define SENSOR_MASK_AHT_HUM     (1U << 1) // Bit 1: Độ ẩm AHT20 (I2C)
#define SENSOR_MASK_BMP_PRESS   (1U << 2) // Bit 2: Áp suất BMP280 (SPI)
#define SENSOR_MASK_BMP_TEMP    (1U << 3) // Bit 3: Nhiệt độ BMP280 (SPI)
#define SENSOR_MASK_ALL         (0x0FU)

#define BLE_DEVICE_NAME_MAX     14

// Cấu trúc thông số cấu hình toàn hệ thống (điều chỉnh nóng từ PC qua UART)
typedef struct {
  uint32_t sample_period_ms;              // Chu kỳ đo cảm biến (200..60000 ms)
  uint32_t ble_adv_interval_ms;           // Chu kỳ quảng bá BLE (20..10240 ms)
  uint8_t  filter_mode;                   // Chế độ lọc (0: RAW, 1: MovAvg, 2: EMA, 3: Median)
  uint8_t  sensor_mask;                   // Thông tin cảm biến cần lấy (1..15)
  bool     stream_uart_enable;            // Tự động gửi dữ liệu định kỳ lên PC
  float    temp_alert_thresh;             // Ngưỡng cảnh báo nhiệt độ cao (°C)
  char     device_name[BLE_DEVICE_NAME_MAX + 1]; // Tên thiết bị quảng bá BLE
} system_config_t;

void app_init(void);
void app_process_action(void);

#endif // APP_H
