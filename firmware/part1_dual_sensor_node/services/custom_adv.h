/***************************************************************************//**
 * @file custom_adv.h
 * @brief BLE Advertising Service (Nâng cấp từ custom_adv.h của bt_soc_empty).
 *
 * Cấu trúc gói tin quảng bá BLE (Length-Type-Value, tối đa 31 bytes):
 *   - Flags (3 bytes)                   : 02 01 06
 *   - Manufacturer Specific Data (12 B) : 0B FF FF 02 [AHT_T:2B] [AHT_H:2B] [BMP_P:2B] [BMP_T:2B]
 *   - Local Name (2 + len bytes)        : [1+len] 09 [ASCII Name, ví dụ "Nhom10_ENV"]
 ******************************************************************************/
#ifndef SERVICES_BLE_CUSTOM_ADV_H_
#define SERVICES_BLE_CUSTOM_ADV_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "sl_bt_api.h"
#include "app_assert.h"

#define NAME_MAX_LENGTH     14
#define FLAG                0x06
#define COMPANY_ID          0x02FF

#pragma pack(push, 1)
typedef struct
{
  // 1. Flags AD Element (3 bytes)
  uint8_t len_flags;
  uint8_t type_flags;
  uint8_t val_flags;

  // 2. Manufacturer Specific Data AD Element (12 bytes tổng cộng)
  uint8_t len_manuf;
  uint8_t type_manuf;
  uint8_t company_LO;
  uint8_t company_HI;

  // Dữ liệu từ 2 cảm biến (8 bytes Little-Endian)
  uint8_t aht_temp_LO;      // Thông tin 1: Nhiệt độ AHT20 (°C * 100)
  uint8_t aht_temp_HI;
  uint8_t aht_hum_LO;       // Thông tin 2: Độ ẩm AHT20 (%RH * 100)
  uint8_t aht_hum_HI;
  uint8_t bmp_press_LO;     // Thông tin 3: Áp suất BMP280 (hPa * 10)
  uint8_t bmp_press_HI;
  uint8_t bmp_temp_LO;      // Thông tin 4: Nhiệt độ BMP280 (°C * 100)
  uint8_t bmp_temp_HI;

  // 3. Complete / Shortened Local Name AD Element
  uint8_t len_name;
  uint8_t type_name;
  char    name[NAME_MAX_LENGTH];

  // Bookkeeping (không nằm trong payload gửi qua BLE)
  char    dummy;
  uint8_t data_size;
} CustomAdv_t;
#pragma pack(pop)

void fill_adv_packet(CustomAdv_t *pData,
                     uint8_t flags,
                     uint16_t companyID,
                     int16_t aht_temp_x100,
                     uint16_t aht_hum_x100,
                     uint16_t bmp_press_x10,
                     int16_t bmp_temp_x100,
                     const char *name);

void update_adv_timing(uint8_t advertising_set_handle, uint32_t adv_interval_ms);

void start_adv(CustomAdv_t *pData, uint8_t advertising_set_handle, uint32_t adv_interval_ms);

void update_adv_data(CustomAdv_t *pData,
                     uint8_t advertising_set_handle,
                     int16_t aht_temp_x100,
                     uint16_t aht_hum_x100,
                     uint16_t bmp_press_x10,
                     int16_t bmp_temp_x100);

#ifdef __cplusplus
}
#endif

#endif /* SERVICES_BLE_CUSTOM_ADV_H_ */
