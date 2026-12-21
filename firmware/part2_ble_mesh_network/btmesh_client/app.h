/***************************************************************************//**
 * @file app.h
 * @brief Application interface for BLE Mesh Vendor Client (Câu 3 - AHT20).
 ******************************************************************************/
#ifndef APP_H
#define APP_H

#include <stdint.h>
#include <stdbool.h>

/* ============================================================================
 * CHẾ ĐỘ CẢM BIẾN AHT20 (giống Do_an_cuoi_ky/app.h):
 *   0 : Chỉ dùng cảm biến AHT20 THẬT trên I2C0 (PB00-SCL, PB01-SDA)
 *   1 : Ưu tiên AHT20 THẬT, tự động chuyển sang mô phỏng nếu chưa cắm cảm biến
 *   2 : Chạy mô phỏng hoàn toàn (dùng test mạng Mesh khi chưa có cảm biến)
 * ============================================================================ */
#define AHT20_SIM_MODE                  0

void app_init(void);
void app_process_action(void);

#endif // APP_H
