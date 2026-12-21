/***************************************************************************//**
 * @file i2c_bus.h
 * @brief HAL Layer - Giao tiếp I2C0 (PB00-SCL, PB01-SDA) trên EFR32xG21.
 *        Tham khảo trực tiếp từ Do_an_cuoi_ky/drivers/i2c/i2c_bus.h.
 *        Hỗ trợ tự động chạy với em_i2c.h mà không cần cài thêm I2CSPM.
 ******************************************************************************/
#ifndef I2C_BUS_H_
#define I2C_BUS_H_

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "em_i2c.h"
#include "em_gpio.h"

// Cấu hình chân I2C0 trên EXP Header của BRD4001A + BRD4180B
#define I2C_BUS_PERIPH              I2C0
#define I2C_BUS_INDEX               0
#define I2C_BUS_SCL_PORT            gpioPortB
#define I2C_BUS_SCL_PIN             0   // EXP_7 (PB00)
#define I2C_BUS_SDA_PORT            gpioPortB
#define I2C_BUS_SDA_PIN             1   // EXP_9 (PB01)

void i2c_bus_init(void);
void i2c_bus_scan(void);

I2C_TransferReturn_TypeDef i2c_write(uint8_t address,
                                     const uint8_t *data,
                                     size_t length);

I2C_TransferReturn_TypeDef i2c_read(uint8_t address,
                                    uint8_t *data,
                                    size_t length);

I2C_TransferReturn_TypeDef i2c_write_read(uint8_t address,
                                          const uint8_t *write_data,
                                          size_t write_length,
                                          uint8_t *read_data,
                                          size_t read_length);

I2C_TransferReturn_TypeDef i2c_write_register(uint8_t address,
                                               uint8_t reg,
                                               uint8_t value);

I2C_TransferReturn_TypeDef i2c_read_registers(uint8_t address,
                                               uint8_t start_reg,
                                               uint8_t *data,
                                               size_t length);

#endif /* I2C_BUS_H_ */
