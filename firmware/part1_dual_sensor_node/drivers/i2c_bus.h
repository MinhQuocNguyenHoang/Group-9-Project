/***************************************************************************//**
 * @file i2c_bus.h
 * @brief HAL Layer - Giao tiếp I2C0 (PB00-SCL, PB01-SDA) trên EFR32xG21.
 *        Chuẩn hóa từ i2c.zip (Lab 2), hỗ trợ tự động chạy cả khi chưa cài
 *        component I2CSPM trong bt_soc_empty.slcp (dùng trực tiếp em_i2c.h).
 ******************************************************************************/
#ifndef DRIVERS_I2C_I2C_BUS_H_
#define DRIVERS_I2C_I2C_BUS_H_

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "em_i2c.h"
#include "em_gpio.h"

// Cấu hình chân I2C0 trên EXP Header của BRD4001A + BRD4180B (đúng Lab 2)
#define I2C_BUS_PERIPH              I2C0
#define I2C_BUS_INDEX               0
#define I2C_BUS_SCL_PORT            gpioPortB
#define I2C_BUS_SCL_PIN             0   // EXP_7 (PB00)
#define I2C_BUS_SDA_PORT            gpioPortB
#define I2C_BUS_SDA_PIN             1   // EXP_9 (PB01)

/**************************************************************************//**
 * @brief Khởi tạo phần cứng bus I2C0 (100 kHz Standard Mode + Bus Recovery).
 *****************************************************************************/
void i2c_bus_init(void);

/**************************************************************************//**
 * @brief Quét toàn bộ địa chỉ I2C 7-bit (0x08..0x77) trên I2C0 (PB00/PB01)
 *        và in kết quả chẩn đoán chi tiết lên Serial 1 (VCOM).
 *****************************************************************************/
void i2c_bus_scan(void);

/* Địa chỉ address truyền vào là địa chỉ I2C 7-bit (ví dụ AHT20 = 0x38) */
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

#endif /* DRIVERS_I2C_I2C_BUS_H_ */
