/***************************************************************************//**
 * @file sensor_filter.h
 * @brief Middleware Layer - Module lọc nhiễu tín hiệu số cho AHT20 & BMP280.
 *        Hỗ trợ 4 chế độ lọc có thể chuyển đổi nóng qua UART từ PC:
 *          - 0: RAW (Dữ liệu thô)
 *          - 1: Moving Average (Trung bình trượt N=5 mẫu)
 *          - 2: EMA (Exponential Moving Average, alpha = 0.30)
 *          - 3: Median Filter (Lọc trung vị N=3 mẫu khử nhiễu xung đột biến)
 ******************************************************************************/
#ifndef MIDDLEWARE_FILTER_SENSOR_FILTER_H_
#define MIDDLEWARE_FILTER_SENSOR_FILTER_H_

#include <stdint.h>
#include "sensors/aht20/aht20.h"
#include "sensors/bmp280/bmp280.h"

typedef enum {
  FILTER_MODE_RAW        = 0,
  FILTER_MODE_MOVING_AVG = 1,
  FILTER_MODE_EMA        = 2,
  FILTER_MODE_MEDIAN     = 3
} sensor_filter_mode_t;

void sensor_filter_reset(void);

void sensor_filter_apply(uint8_t mode,
                         const aht20_data_t *aht_raw,
                         const bmp280_data_t *bmp_raw,
                         aht20_data_t *aht_out,
                         bmp280_data_t *bmp_out);

const char *sensor_filter_mode_name(uint8_t mode);

#endif /* MIDDLEWARE_FILTER_SENSOR_FILTER_H_ */
