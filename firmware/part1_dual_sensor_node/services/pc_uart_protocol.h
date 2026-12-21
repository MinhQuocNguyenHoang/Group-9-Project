/***************************************************************************//**
 * @file pc_uart_protocol.h
 * @brief UART Command & Telemetry Service - Giao tiếp 2 chiều giữa EFR32xG21
 *        và ứng dụng C trên PC qua VCOM (sl_iostream_vcom_handle, 115200 8N1).
 ******************************************************************************/
#ifndef SERVICES_UART_CMD_PC_UART_PROTOCOL_H_
#define SERVICES_UART_CMD_PC_UART_PROTOCOL_H_

#include <stdint.h>
#include <stdbool.h>
#include "app.h"
#include "sensors/aht20/aht20.h"
#include "sensors/bmp280/bmp280.h"

// Các sự kiện cấu hình thay đổi từ PC gửi xuống
typedef enum {
  PC_CMD_EVT_PERIOD_CHANGED = 0,
  PC_CMD_EVT_BLE_INT_CHANGED,
  PC_CMD_EVT_FILTER_CHANGED,
  PC_CMD_EVT_MASK_CHANGED,
  PC_CMD_EVT_NAME_CHANGED,
  PC_CMD_EVT_THRESH_CHANGED,
  PC_CMD_EVT_STREAM_CHANGED,
  PC_CMD_EVT_RESET_CFG,
  PC_CMD_EVT_GET_NOW
} pc_cmd_event_t;

typedef void (*pc_cmd_callback_t)(pc_cmd_event_t evt);

void pc_uart_init(system_config_t *cfg, pc_cmd_callback_t cb);

/**************************************************************************//**
 * @brief Tính XOR checksum 8-bit cho nội dung khung bản tin (giữa '$' và '*').
 *****************************************************************************/
uint8_t pc_uart_calc_checksum(const char *body);

/**************************************************************************//**
 * @brief Quét nhận ký tự từ VCOM RX buffer (non-blocking), kiểm tra khung &
 *        checksum và phân tích lệnh khi gặp '\r' hoặc '\n'.
 *****************************************************************************/
void pc_uart_poll(void);

#define PC_UART_BLE_PAYLOAD_LEN 8U

/**************************************************************************//**
 * @brief Gửi bản tin dữ liệu cảm biến chuẩn hóa có XOR checksum lên PC:
 *        $DATA,<id>,<aht_t>,<aht_h>,<bmp_p>,<bmp_t>,<bmp_alt>,<period>,
 *              <ble_int>,<filter>,<mask>,<alert>,<aht_ok>,<bmp_ok>,
 *              <ble_payload_hex16>*<XX>\r\n
 *        Trong đó <ble_payload_hex16> là 8 byte dữ liệu cảm biến trong gói
 *        BLE Manufacturer Data ([AHT_T:2B][AHT_H:2B][BMP_P:2B][BMP_T:2B]).
 *****************************************************************************/
void pc_uart_send_data_frame(uint32_t sample_id,
                             const system_config_t *cfg,
                             const aht20_data_t *aht,
                             const bmp280_data_t *bmp,
                             const uint8_t *ble_payload);

/**************************************************************************//**
 * @brief Gửi bản tin cấu hình hiện tại có XOR checksum lên PC.
 *****************************************************************************/
void pc_uart_send_config_frame(const system_config_t *cfg);

#endif /* SERVICES_UART_CMD_PC_UART_PROTOCOL_H_ */
