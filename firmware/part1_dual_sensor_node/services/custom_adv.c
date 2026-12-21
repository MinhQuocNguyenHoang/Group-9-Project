/***************************************************************************//**
 * @file custom_adv.c
 * @brief Triển khai đóng gói và phát quảng bá BLE cho dữ liệu AHT20 + BMP280.
 ******************************************************************************/
#include <string.h>
#include "services/ble/custom_adv.h"

void fill_adv_packet(CustomAdv_t *pData,
                     uint8_t flags,
                     uint16_t companyID,
                     int16_t aht_temp_x100,
                     uint16_t aht_hum_x100,
                     uint16_t bmp_press_x10,
                     int16_t bmp_temp_x100,
                     const char *name)
{
  size_t n;

  // 1. Flags
  pData->len_flags  = 0x02U;
  pData->type_flags = 0x01U;
  pData->val_flags  = flags;

  // 2. Manufacturer Specific Data: 1(type) + 2(CompanyID) + 8(Sensor payload) = 11 bytes
  pData->len_manuf  = 11U;
  pData->type_manuf = 0xFFU;
  pData->company_LO = (uint8_t)(companyID & 0xFFU);
  pData->company_HI = (uint8_t)((companyID >> 8) & 0xFFU);

  pData->aht_temp_LO  = (uint8_t)((uint16_t)aht_temp_x100 & 0xFFU);
  pData->aht_temp_HI  = (uint8_t)(((uint16_t)aht_temp_x100 >> 8) & 0xFFU);

  pData->aht_hum_LO   = (uint8_t)(aht_hum_x100 & 0xFFU);
  pData->aht_hum_HI   = (uint8_t)((aht_hum_x100 >> 8) & 0xFFU);

  pData->bmp_press_LO = (uint8_t)(bmp_press_x10 & 0xFFU);
  pData->bmp_press_HI = (uint8_t)((bmp_press_x10 >> 8) & 0xFFU);

  pData->bmp_temp_LO  = (uint8_t)((uint16_t)bmp_temp_x100 & 0xFFU);
  pData->bmp_temp_HI  = (uint8_t)(((uint16_t)bmp_temp_x100 >> 8) & 0xFFU);

  // 3. Local Name
  n = strlen(name);
  if (n > NAME_MAX_LENGTH) {
    pData->type_name = 0x08U; // Shortened Local Name
    n = NAME_MAX_LENGTH;
  } else {
    pData->type_name = 0x09U; // Complete Local Name
  }

  memset(pData->name, 0, NAME_MAX_LENGTH);
  memcpy(pData->name, name, n);
  pData->len_name = (uint8_t)(1U + n);

  // 4. Tổng kích thước payload thực tế (<= 31 bytes)
  pData->data_size = (uint8_t)(3U + (1U + pData->len_manuf) + (1U + pData->len_name));
}

void update_adv_timing(uint8_t advertising_set_handle, uint32_t adv_interval_ms)
{
  if (advertising_set_handle == 0xFFU) {
    return;
  }

  if (adv_interval_ms < 20U)    adv_interval_ms = 20U;
  if (adv_interval_ms > 10240U) adv_interval_ms = 10240U;

  // Đơn vị thời gian BLE = 0.625 ms (interval_units = ms * 1.6)
  uint32_t units = (adv_interval_ms * 16U) / 10U;
  sl_status_t sc = sl_bt_advertiser_set_timing(advertising_set_handle,
                                               units,
                                               units,
                                               0,
                                               0);
  app_assert_status(sc);
}

void start_adv(CustomAdv_t *pData, uint8_t advertising_set_handle, uint32_t adv_interval_ms)
{
  sl_status_t sc;

  // Dừng quảng bá hiện tại (nếu đang chạy) để thay đổi chu kỳ BLE an toàn và có hiệu lực ngay
  (void)sl_bt_advertiser_stop(advertising_set_handle);

  update_adv_timing(advertising_set_handle, adv_interval_ms);

  sc = sl_bt_legacy_advertiser_set_data(advertising_set_handle,
                                        0,
                                        pData->data_size,
                                        (const uint8_t *)pData);
  app_assert_status(sc);

  sc = sl_bt_legacy_advertiser_start(advertising_set_handle,
                                     sl_bt_legacy_advertiser_connectable);
  app_assert_status(sc);
}

void update_adv_data(CustomAdv_t *pData,
                     uint8_t advertising_set_handle,
                     int16_t aht_temp_x100,
                     uint16_t aht_hum_x100,
                     uint16_t bmp_press_x10,
                     int16_t bmp_temp_x100)
{
  if (pData == NULL) {
    return;
  }

  pData->aht_temp_LO  = (uint8_t)((uint16_t)aht_temp_x100 & 0xFFU);
  pData->aht_temp_HI  = (uint8_t)(((uint16_t)aht_temp_x100 >> 8) & 0xFFU);

  pData->aht_hum_LO   = (uint8_t)(aht_hum_x100 & 0xFFU);
  pData->aht_hum_HI   = (uint8_t)((aht_hum_x100 >> 8) & 0xFFU);

  pData->bmp_press_LO = (uint8_t)(bmp_press_x10 & 0xFFU);
  pData->bmp_press_HI = (uint8_t)((bmp_press_x10 >> 8) & 0xFFU);

  pData->bmp_temp_LO  = (uint8_t)((uint16_t)bmp_temp_x100 & 0xFFU);
  pData->bmp_temp_HI  = (uint8_t)(((uint16_t)bmp_temp_x100 >> 8) & 0xFFU);

  if (advertising_set_handle == 0xFFU) {
    return;
  }

  sl_status_t sc = sl_bt_legacy_advertiser_set_data(advertising_set_handle,
                                                    0,
                                                    pData->data_size,
                                                    (const uint8_t *)pData);
  app_assert_status(sc);
}
