/***************************************************************************//**
 * @file spi_bus.h
 * @brief HAL Layer - Giao tiếp SPI Master 4 dây trên USART2 (EFR32xG21).
 *        Quản lý dùng chung bus SPI (PC00-MOSI, PC01-MISO, PC02-SCLK) an toàn
 *        giữa cảm biến BMP280 (CSB = PD02, Active Low) và Memory LCD-TFT
 *        LS013B7DH03 (SCS = PC03, Active High).
 *
 * Sơ đồ chân SPI trên 20-pin EXP Header (BRD4001A):
 *   - MOSI (SDI) : PC00 (EXP_4)
 *   - MISO (SDO) : PC01 (EXP_6)
 *   - SCLK (SCK) : PC02 (EXP_8)
 *   - BMP280 CSB : PD02 (EXP_11 - Active Low)
 *   - LCD SCS    : PC03 (Internal Mainboard - Active High)
 ******************************************************************************/
#ifndef DRIVERS_SPI_SPI_BUS_H_
#define DRIVERS_SPI_SPI_BUS_H_

#include <stdint.h>
#include <stddef.h>
#include "em_gpio.h"
#include "em_usart.h"

#define SPI_BUS_USART               USART2
#define SPI_BUS_CLOCK               cmuClock_USART2

#define SPI_BUS_MOSI_PORT           gpioPortC
#define SPI_BUS_MOSI_PIN            0   // EXP_4
#define SPI_BUS_MISO_PORT           gpioPortC
#define SPI_BUS_MISO_PIN            1   // EXP_6
#define SPI_BUS_CLK_PORT            gpioPortC
#define SPI_BUS_CLK_PIN             2   // EXP_8

// Chân chọn chip (Chip Select) của các thiết bị dùng chung bus SPI USART2
#define SPI_CS_BMP280_PORT          gpioPortD
#define SPI_CS_BMP280_PIN           2   // EXP_11 (Active Low)

#define SPI_CS_MEMLCD_PORT          gpioPortC
#define SPI_CS_MEMLCD_PIN           3   // Mainboard LCD (Active High)

/**************************************************************************//**
 * @brief Khởi tạo phần cứng SPI Master trên USART2 (Mode 0, MSB First, 500 kHz)
 *        dùng chung ổn định cho cả BMP280 và Memory LCD LS013B7DH03,
 *        đồng thời đặt trạng thái nghỉ an toàn cho cả CS của BMP280 và LCD.
 *****************************************************************************/
void spi_bus_init(void);

/**************************************************************************//**
 * @brief Chuẩn bị bus SPI cho BMP280 (đảm bảo LCD CS = LOW, xả RX FIFO,
 *        kéo BMP280 CSB xuống LOW).
 *****************************************************************************/
void spi_bus_select_bmp280(void);

/**************************************************************************//**
 * @brief Kết thúc phiên truyền BMP280 (kéo BMP280 CSB lên HIGH).
 *****************************************************************************/
void spi_bus_deselect_bmp280(void);

/**************************************************************************//**
 * @brief Truyền và nhận đồng thời 1 byte trên bus SPI USART2.
 *****************************************************************************/
uint8_t spi_bus_transfer_byte(uint8_t tx_byte);

/**************************************************************************//**
 * @brief Xả sạch bộ đệm RX FIFO của USART2.
 *****************************************************************************/
void spi_bus_rx_flush(void);

/**************************************************************************//**
 * @brief Chạy bộ tự kiểm tra phần cứng/phần mềm bus SPI USART2 (gọi qua lệnh
 *        UART "TEST:SPI"): đọc thanh ghi USART2, kiểm tra chân MISO/CSB bị ghì,
 *        test Loopback MOSI<->MISO, và dò BMP280 ở Mode 0 (500k/100k) & Mode 3.
 *****************************************************************************/
void spi_bus_run_diagnostic(void);

#endif /* DRIVERS_SPI_SPI_BUS_H_ */
