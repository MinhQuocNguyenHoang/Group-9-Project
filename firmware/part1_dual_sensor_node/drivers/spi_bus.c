/***************************************************************************//**
 * @file spi_bus.c
 * @brief Triển khai HAL Bus SPI 4 dây trên USART2 (EFR32xG21) dùng chung an toàn
 *        giữa cảm biến BMP280 (SPI 4-wire) và Memory LCD-TFT LS013B7DH03.
 ******************************************************************************/
#include "drivers/spi/spi_bus.h"
#include "em_cmu.h"
#include "sl_udelay.h"
#include "app_log.h"
#include <stdbool.h>

#define SPI_BUS_BMP280_BAUDRATE_HZ  500000U
#define SPI_BUS_LCD_BAUDRATE_HZ     1000000U

static uint32_t s_saved_ctrl = 0;

void spi_bus_init(void)
{
  CMU_ClockEnable(cmuClock_GPIO, true);
  CMU_ClockEnable(SPI_BUS_CLOCK, true);

  // Đặt trạng thái nghỉ (Idle / Deselected) cho cả 2 thiết bị trên bus SPI:
  // - BMP280 CSB tích cực mức THẤP -> Idle = 1 (HIGH)
  // - Memory LCD SCS tích cực mức CAO -> Idle = 0 (LOW)
  GPIO_PinModeSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN, gpioModePushPull, 1);
  GPIO_PinModeSet(SPI_CS_MEMLCD_PORT, SPI_CS_MEMLCD_PIN, gpioModePushPull, 0);

  int idx = USART_NUM(SPI_BUS_USART);

  // Chỉ khởi tạo USART2 ở Mode 0 (cho LCD) nếu LCD chưa bật USART2
  if ((SPI_BUS_USART->EN & USART_EN_EN) == 0U) {
    USART_InitSync_TypeDef init = USART_INITSYNC_DEFAULT;
    init.baudrate  = SPI_BUS_LCD_BAUDRATE_HZ;
    init.clockMode = usartClockMode0;
    init.msbf      = true;
    init.master    = true;

    GPIO_PinModeSet(SPI_BUS_MOSI_PORT, SPI_BUS_MOSI_PIN, gpioModePushPull, 0);
    GPIO_PinModeSet(SPI_BUS_CLK_PORT,  SPI_BUS_CLK_PIN,  gpioModePushPull, 0);
    USART_InitSync(SPI_BUS_USART, &init);

    GPIO->USARTROUTE[idx].TXROUTE =
        ((uint32_t)SPI_BUS_MOSI_PORT << _GPIO_USART_TXROUTE_PORT_SHIFT) |
        ((uint32_t)SPI_BUS_MOSI_PIN  << _GPIO_USART_TXROUTE_PIN_SHIFT);
    GPIO->USARTROUTE[idx].CLKROUTE =
        ((uint32_t)SPI_BUS_CLK_PORT  << _GPIO_USART_CLKROUTE_PORT_SHIFT) |
        ((uint32_t)SPI_BUS_CLK_PIN   << _GPIO_USART_CLKROUTE_PIN_SHIFT);
  }

  // Luôn bật chân MISO (PC01) và định tuyến RXROUTE cho USART2
  GPIO_PinModeSet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN, gpioModeInput, 0);
  GPIO->USARTROUTE[idx].RXROUTE =
      ((uint32_t)SPI_BUS_MISO_PORT << _GPIO_USART_RXROUTE_PORT_SHIFT) |
      ((uint32_t)SPI_BUS_MISO_PIN  << _GPIO_USART_RXROUTE_PIN_SHIFT);
  GPIO->USARTROUTE[idx].ROUTEEN |= GPIO_USART_ROUTEEN_TXPEN
                                 | GPIO_USART_ROUTEEN_RXPEN
                                 | GPIO_USART_ROUTEEN_CLKPEN;
}

void spi_bus_rx_flush(void)
{
  while (SPI_BUS_USART->STATUS & USART_STATUS_RXDATAV) {
    (void)USART_Rx(SPI_BUS_USART);
  }
}

void spi_bus_select_bmp280(void)
{
  int idx = USART_NUM(SPI_BUS_USART);

  // Giữ LCD CS (PC03, tích cực CAO) ở mức THẤP trong khi giao tiếp BMP280
  GPIO_PinModeSet(SPI_CS_MEMLCD_PORT, SPI_CS_MEMLCD_PIN, gpioModePushPull, 0);

  if ((SPI_BUS_USART->EN & USART_EN_EN) == 0U) {
    spi_bus_init();
  }

  // Lưu cấu hình LCD (Mode 0) và chuyển sang Mode 3 (CLKPOL=1, CLKPHA=1, SMSDELAY=0) giống bt_soc_empty_4
  s_saved_ctrl = SPI_BUS_USART->CTRL;
  USART_BaudrateSyncSet(SPI_BUS_USART, 0U, SPI_BUS_BMP280_BAUDRATE_HZ);
  SPI_BUS_USART->CTRL = (s_saved_ctrl & ~(USART_CTRL_CLKPOL | USART_CTRL_CLKPHA | USART_CTRL_SMSDELAY))
                      | USART_CTRL_CLKPOL | USART_CTRL_CLKPHA;

  // Đảm bảo chân MISO (PC01) và RXROUTE/ROUTEEN luôn được định tuyến đúng trước mỗi phiên đọc
  GPIO_PinModeSet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN, gpioModeInput, 0);
  GPIO->USARTROUTE[idx].RXROUTE =
      ((uint32_t)SPI_BUS_MISO_PORT << _GPIO_USART_RXROUTE_PORT_SHIFT) |
      ((uint32_t)SPI_BUS_MISO_PIN  << _GPIO_USART_RXROUTE_PIN_SHIFT);
  GPIO->USARTROUTE[idx].ROUTEEN |= GPIO_USART_ROUTEEN_RXPEN
                                 | GPIO_USART_ROUTEEN_TXPEN
                                 | GPIO_USART_ROUTEEN_CLKPEN;

  // Xả sạch RX FIFO và cờ tràn RXOF
  SPI_BUS_USART->CMD = USART_CMD_CLEARRX;
  USART_IntClear(SPI_BUS_USART, USART_IF_RXOF);

  // Kéo BMP280 CSB xuống LOW bắt đầu giao tiếp
  GPIO_PinOutClear(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
}

void spi_bus_deselect_bmp280(void)
{
  GPIO_PinOutSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  // Khôi phục lại cấu hình USART2->CTRL (Mode 0) cho Memory LCD
  SPI_BUS_USART->CTRL = s_saved_ctrl;
}

uint8_t spi_bus_transfer_byte(uint8_t tx_byte)
{
  return USART_SpiTransfer(SPI_BUS_USART, tx_byte);
}

static void spi_bus_init_with_params(uint32_t baudrate, USART_ClockMode_TypeDef mode)
{
  CMU_ClockEnable(cmuClock_GPIO, true);
  CMU_ClockEnable(SPI_BUS_CLOCK, true);

  GPIO_PinModeSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN, gpioModePushPull, 1);
  GPIO_PinModeSet(SPI_CS_MEMLCD_PORT, SPI_CS_MEMLCD_PIN, gpioModePushPull, 0);

  unsigned int clk_idle = ((mode == usartClockMode2) || (mode == usartClockMode3)) ? 1U : 0U;
  GPIO_PinModeSet(SPI_BUS_MOSI_PORT, SPI_BUS_MOSI_PIN, gpioModePushPull, 0);
  GPIO_PinModeSet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN, gpioModeInput, 0);
  GPIO_PinModeSet(SPI_BUS_CLK_PORT,  SPI_BUS_CLK_PIN,  gpioModePushPull, clk_idle);

  USART_InitSync_TypeDef init = USART_INITSYNC_DEFAULT;
  init.baudrate  = baudrate;
  init.clockMode = mode;
  init.msbf      = true;
  init.master    = true;
  USART_InitSync(SPI_BUS_USART, &init);

  int idx = USART_NUM(SPI_BUS_USART);
  GPIO->USARTROUTE[idx].TXROUTE =
      ((uint32_t)SPI_BUS_MOSI_PORT << _GPIO_USART_TXROUTE_PORT_SHIFT) |
      ((uint32_t)SPI_BUS_MOSI_PIN  << _GPIO_USART_TXROUTE_PIN_SHIFT);
  GPIO->USARTROUTE[idx].RXROUTE =
      ((uint32_t)SPI_BUS_MISO_PORT << _GPIO_USART_RXROUTE_PORT_SHIFT) |
      ((uint32_t)SPI_BUS_MISO_PIN  << _GPIO_USART_RXROUTE_PIN_SHIFT);
  GPIO->USARTROUTE[idx].CLKROUTE =
      ((uint32_t)SPI_BUS_CLK_PORT  << _GPIO_USART_CLKROUTE_PORT_SHIFT) |
      ((uint32_t)SPI_BUS_CLK_PIN   << _GPIO_USART_CLKROUTE_PIN_SHIFT);
  GPIO->USARTROUTE[idx].ROUTEEN =
      GPIO_USART_ROUTEEN_TXPEN |
      GPIO_USART_ROUTEEN_RXPEN |
      GPIO_USART_ROUTEEN_CLKPEN;
}

static uint8_t spi_diag_read_reg(uint8_t reg_addr)
{
  GPIO_PinOutClear(SPI_CS_MEMLCD_PORT, SPI_CS_MEMLCD_PIN);
  SPI_BUS_USART->CMD = USART_CMD_CLEARRX;
  USART_IntClear(SPI_BUS_USART, USART_IF_RXOF);
  spi_bus_rx_flush();

  GPIO_PinOutClear(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  sl_udelay_wait(10);
  (void)USART_SpiTransfer(SPI_BUS_USART, (uint8_t)(reg_addr | 0x80U));
  uint8_t val = USART_SpiTransfer(SPI_BUS_USART, 0xFFU);

  uint32_t timeout = 10000U;
  while (((SPI_BUS_USART->STATUS & USART_STATUS_TXC) == 0U) && (timeout > 0U)) {
    timeout--;
  }
  sl_udelay_wait(10);
  GPIO_PinOutSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  spi_bus_rx_flush();
  return val;
}

void spi_bus_run_diagnostic(void)
{
  int idx = USART_NUM(SPI_BUS_USART);

  app_log("\r\n================ [SPI DIAGNOSTIC] ================\r\n");

  // 1. In trạng thái thanh ghi USART2 & GPIO trước khi test
  app_log("[1] USART2 Regs: EN=0x%lX CTRL=0x%08lX STATUS=0x%08lX CLKDIV=0x%lX\r\n",
          (unsigned long)SPI_BUS_USART->EN,
          (unsigned long)SPI_BUS_USART->CTRL,
          (unsigned long)SPI_BUS_USART->STATUS,
          (unsigned long)SPI_BUS_USART->CLKDIV);
  app_log("    ROUTEEN=0x%lX TX=0x%lX RX=0x%lX CLK=0x%lX\r\n",
          (unsigned long)GPIO->USARTROUTE[idx].ROUTEEN,
          (unsigned long)GPIO->USARTROUTE[idx].TXROUTE,
          (unsigned long)GPIO->USARTROUTE[idx].RXROUTE,
          (unsigned long)GPIO->USARTROUTE[idx].CLKROUTE);

  // 2. Kiểm tra chân CSB (PD02) có điều khiển được HIGH/LOW không (kiểm tra xung đột LED0 / chạm mạch)
  GPIO_PinOutClear(SPI_CS_MEMLCD_PORT, SPI_CS_MEMLCD_PIN);
  GPIO_PinModeSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN, gpioModePushPull, 1);
  sl_udelay_wait(50);
  unsigned int csb_hi = GPIO_PinInGet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  GPIO_PinOutClear(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  sl_udelay_wait(50);
  unsigned int csb_lo = GPIO_PinInGet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  GPIO_PinOutSet(SPI_CS_BMP280_PORT, SPI_CS_BMP280_PIN);
  sl_udelay_wait(50);
  app_log("[2] CSB(PD02) test: set_HI=%u (expect 1), set_LO=%u (expect 0) -> %s\r\n",
          csb_hi, csb_lo, ((csb_hi == 1U) && (csb_lo == 0U)) ? "OK" : "FAIL (PIN STUCK!)");

  // 3. Kiểm tra chân MISO (PC01) lúc CSB=HIGH (BMP280 thả nổi) xem có bị VCOM_RTS hay mạch ngoài ghì không
  GPIO_PinModeSet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN, gpioModeInputPull, 1);
  sl_udelay_wait(50);
  unsigned int miso_pu = GPIO_PinInGet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN);
  GPIO_PinModeSet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN, gpioModeInputPull, 0);
  sl_udelay_wait(50);
  unsigned int miso_pd = GPIO_PinInGet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN);
  GPIO_PinModeSet(SPI_BUS_MISO_PORT, SPI_BUS_MISO_PIN, gpioModeInput, 0);
  app_log("[3] MISO(PC01) idle test (CSB=HI): PullUp=%u (expect 1), PullDown=%u (expect 0)\r\n",
          miso_pu, miso_pd);
  if ((miso_pu == 0U) && (miso_pd == 0U)) {
    app_log("    -> WARNING: PC01 bi ghi cung muc LOW (check VCOM_RTS / cham GND / SDO)!\r\n");
  } else if ((miso_pu == 1U) && (miso_pd == 1U)) {
    app_log("    -> WARNING: PC01 bi keo cung muc HIGH (check VCOM_RTS / cham 3.3V)!\r\n");
  } else {
    app_log("    -> OK: PC01 tu do, khong bi VCOM_RTS ghi cung.\r\n");
  }

  // 4. Test SPI Loopback (chi PASS khi thao BMP280 va noi tat PC00 <-> PC01)
  spi_bus_init_with_params(500000U, usartClockMode0);
  const uint8_t tx_pat[4] = { 0xA5U, 0x5AU, 0xD0U, 0x3CU };
  uint8_t rx_pat[4] = { 0 };
  SPI_BUS_USART->CMD = USART_CMD_CLEARRX;
  USART_IntClear(SPI_BUS_USART, USART_IF_RXOF);
  spi_bus_rx_flush();
  for (int i = 0; i < 4; i++) {
    rx_pat[i] = USART_SpiTransfer(SPI_BUS_USART, tx_pat[i]);
  }
  bool loopback_ok = (rx_pat[0] == tx_pat[0]) && (rx_pat[1] == tx_pat[1])
                  && (rx_pat[2] == tx_pat[2]) && (rx_pat[3] == tx_pat[3]);
  app_log("[4] Loopback (noi tat PC00<->PC01): TX=[A5 5A D0 3C] RX=[%02X %02X %02X %02X] -> %s\r\n",
          rx_pat[0], rx_pat[1], rx_pat[2], rx_pat[3],
          loopback_ok ? "LOOPBACK PASS (MCU SPI OK!)" : "NO LOOPBACK");

  // 5. Do BMP280 CHIP_ID (0xD0) o 3 cau hinh khac nhau
  spi_bus_init_with_params(500000U, usartClockMode0);
  uint8_t id_m0_500_a = spi_diag_read_reg(0xD0U);
  uint8_t id_m0_500_b = spi_diag_read_reg(0xD0U);
  uint8_t st_m0       = spi_diag_read_reg(0xF3U);
  uint8_t cm_m0       = spi_diag_read_reg(0xF4U);

  spi_bus_init_with_params(100000U, usartClockMode0);
  uint8_t id_m0_100_a = spi_diag_read_reg(0xD0U);
  uint8_t id_m0_100_b = spi_diag_read_reg(0xD0U);

  spi_bus_init_with_params(500000U, usartClockMode3);
  uint8_t id_m3_500_a = spi_diag_read_reg(0xD0U);
  uint8_t id_m3_500_b = spi_diag_read_reg(0xD0U);

  app_log("[5] BMP280 Probe (expect 0x58=BMP280 or 0x60=BME280):\r\n");
  app_log("    Mode 0 @ 500kHz: ID1=0x%02X, ID2=0x%02X (STATUS=0x%02X, CTRL_MEAS=0x%02X)\r\n",
          id_m0_500_a, id_m0_500_b, st_m0, cm_m0);
  app_log("    Mode 0 @ 100kHz: ID1=0x%02X, ID2=0x%02X\r\n",
          id_m0_100_a, id_m0_100_b);
  app_log("    Mode 3 @ 500kHz: ID1=0x%02X, ID2=0x%02X\r\n",
          id_m3_500_a, id_m3_500_b);

  // Khoi phuc lai bus SPI chuan Mode 0 cho Memory LCD (BMP280 se tu chuyen sang Mode 3 khi select)
  spi_bus_init_with_params(SPI_BUS_LCD_BAUDRATE_HZ, usartClockMode0);
  app_log("==================================================\r\n");
}
