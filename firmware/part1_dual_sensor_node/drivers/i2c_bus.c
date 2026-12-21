/***************************************************************************//**
 * @file i2c_bus.c
 * @brief Triển khai HAL Bus I2C0 trên EFR32xG21 (PB00-SCL, PB01-SDA).
 *        Sử dụng sl_clock_manager của Simplicity SDK 2024.6.2, tự tắt ngắt
 *        nút nhấn BTN0/BTN1 và thực hiện I2C Bus Recovery khi khởi tạo.
 ******************************************************************************/
#include "drivers/i2c/i2c_bus.h"
#include "sl_clock_manager.h"
#include "sl_udelay.h"
#include "sl_component_catalog.h"
#include "app_log.h"

#if defined(SL_CATALOG_I2CSPM_PRESENT)
#include "sl_i2cspm_instances.h"
#endif

#define I2C_BUS_TIMEOUT_LOOPS       300000UL

static bool s_i2c_initialized = false;

void i2c_bus_init(void)
{
  if (s_i2c_initialized) {
    return;
  }

  sl_clock_manager_enable_bus_clock(SL_BUS_CLOCK_GPIO);
  sl_clock_manager_enable_bus_clock(SL_BUS_CLOCK_I2C0);

  // Tắt ngắt EXTI trên PB00/PB01 (tránh xung đột với simple_button btn0/btn1 của bt_soc_empty)
  GPIO_IntDisable((1UL << I2C_BUS_SCL_PIN) | (1UL << I2C_BUS_SDA_PIN));
  GPIO_IntClear((1UL << I2C_BUS_SCL_PIN) | (1UL << I2C_BUS_SDA_PIN));

#if !defined(SL_CATALOG_I2CSPM_PRESENT)
  // Phát 9 xung SCL để giải phóng bus I2C nếu slave đang giữ SDA mức thấp sau reset
  GPIO_PinModeSet(I2C_BUS_SCL_PORT, I2C_BUS_SCL_PIN, gpioModePushPull, 1);
  GPIO_PinModeSet(I2C_BUS_SDA_PORT, I2C_BUS_SDA_PIN, gpioModeInputPull, 1);
  for (int i = 0; i < 9; i++) {
    GPIO_PinOutClear(I2C_BUS_SCL_PORT, I2C_BUS_SCL_PIN);
    sl_udelay_wait(5);
    GPIO_PinOutSet(I2C_BUS_SCL_PORT, I2C_BUS_SCL_PIN);
    sl_udelay_wait(5);
  }

  // Cấu hình chân I2C0 Open-Drain + Pull-up + Glitch Filter
  GPIO_PinModeSet(I2C_BUS_SCL_PORT, I2C_BUS_SCL_PIN, gpioModeWiredAndPullUpFilter, 1);
  GPIO_PinModeSet(I2C_BUS_SDA_PORT, I2C_BUS_SDA_PIN, gpioModeWiredAndPullUpFilter, 1);

  // Định tuyến I2C0 ra PB00 (SCL) và PB01 (SDA) trên EFR32xG21
  GPIO->I2CROUTE[I2C_BUS_INDEX].SCLROUTE =
      ((uint32_t)I2C_BUS_SCL_PORT << _GPIO_I2C_SCLROUTE_PORT_SHIFT) |
      ((uint32_t)I2C_BUS_SCL_PIN  << _GPIO_I2C_SCLROUTE_PIN_SHIFT);

  GPIO->I2CROUTE[I2C_BUS_INDEX].SDAROUTE =
      ((uint32_t)I2C_BUS_SDA_PORT << _GPIO_I2C_SDAROUTE_PORT_SHIFT) |
      ((uint32_t)I2C_BUS_SDA_PIN  << _GPIO_I2C_SDAROUTE_PIN_SHIFT);

  GPIO->I2CROUTE[I2C_BUS_INDEX].ROUTEEN =
      GPIO_I2C_ROUTEEN_SCLPEN | GPIO_I2C_ROUTEEN_SDAPEN;

  // Khởi tạo I2C0 Master - Standard Mode (100 kHz)
  I2C_Init_TypeDef i2cInit = I2C_INIT_DEFAULT;
  i2cInit.enable = true;
  i2cInit.master = true;
  i2cInit.freq   = I2C_FREQ_STANDARD_MAX;
  i2cInit.clhr   = i2cClockHLRStandard;
  I2C_Init(I2C_BUS_PERIPH, &i2cInit);
#endif

  s_i2c_initialized = true;
}

static I2C_TransferReturn_TypeDef i2c_transfer_internal(uint8_t address,
                                                        uint16_t flags,
                                                        uint8_t *write_data,
                                                        size_t write_length,
                                                        uint8_t *read_data,
                                                        size_t read_length)
{
  i2c_bus_init();

  I2C_TransferSeq_TypeDef sequence = { 0 };
  sequence.addr        = (uint16_t)((uint16_t)address << 1);
  sequence.flags       = flags;
  sequence.buf[0].data = write_data;
  sequence.buf[0].len  = (uint16_t)write_length;
  sequence.buf[1].data = read_data;
  sequence.buf[1].len  = (uint16_t)read_length;

#if defined(SL_CATALOG_I2CSPM_PRESENT)
  return I2CSPM_Transfer(sl_i2cspm_inst, &sequence);
#else
  I2C_TransferReturn_TypeDef ret = I2C_TransferInit(I2C_BUS_PERIPH, &sequence);
  uint32_t timeout = I2C_BUS_TIMEOUT_LOOPS;

  while ((ret == i2cTransferInProgress) && (timeout > 0UL)) {
    ret = I2C_Transfer(I2C_BUS_PERIPH);
    timeout--;
  }

  if (ret != i2cTransferDone) {
    I2C_BUS_PERIPH->CMD = I2C_CMD_ABORT;
  }
  return ret;
#endif
}

I2C_TransferReturn_TypeDef i2c_write(uint8_t address,
                                     const uint8_t *data,
                                     size_t length)
{
  return i2c_transfer_internal(address, I2C_FLAG_WRITE, (uint8_t *)data, length, NULL, 0);
}

I2C_TransferReturn_TypeDef i2c_read(uint8_t address,
                                    uint8_t *data,
                                    size_t length)
{
  return i2c_transfer_internal(address, I2C_FLAG_READ, data, length, NULL, 0);
}

I2C_TransferReturn_TypeDef i2c_write_read(uint8_t address,
                                          const uint8_t *write_data,
                                          size_t write_length,
                                          uint8_t *read_data,
                                          size_t read_length)
{
  return i2c_transfer_internal(address, I2C_FLAG_WRITE_READ,
                               (uint8_t *)write_data, write_length,
                               read_data, read_length);
}

I2C_TransferReturn_TypeDef i2c_write_register(uint8_t address,
                                               uint8_t reg,
                                               uint8_t value)
{
  uint8_t packet[2] = { reg, value };
  return i2c_write(address, packet, sizeof(packet));
}

I2C_TransferReturn_TypeDef i2c_read_registers(uint8_t address,
                                               uint8_t start_reg,
                                               uint8_t *data,
                                               size_t length)
{
  return i2c_write_read(address, &start_reg, 1, data, length);
}

static const char *i2c_guess_sensor_name(uint8_t addr)
{
  switch (addr) {
    case 0x38: return "AHT20 / AHT10";
    case 0x40: return "Si7021 / HTU21D / INA219";
    case 0x44: return "SHT3x";
    case 0x57: return "MAX30102";
    case 0x68:
    case 0x69: return "MPU6050 / DS3231";
    case 0x76:
    case 0x77: return "BMP280 / BME280";
    default:   return "Unknown I2C Device";
  }
}

void i2c_bus_scan(void)
{
  i2c_bus_init();

  unsigned int scl_lvl = GPIO_PinInGet(I2C_BUS_SCL_PORT, I2C_BUS_SCL_PIN);
  unsigned int sda_lvl = GPIO_PinInGet(I2C_BUS_SDA_PORT, I2C_BUS_SDA_PIN);

  app_log("\r\n--- [I2C0 SCANNER] SCL(PB00)=%u, SDA(PB01)=%u ---\r\n", scl_lvl, sda_lvl);
  if ((scl_lvl == 0U) || (sda_lvl == 0U)) {
    app_log("[I2C0 SCANNER] WARNING: Bus line stuck LOW! Check wiring/GND/pull-up/BTN0-1!\r\n");
  }

  uint8_t found_cnt = 0;
  I2C_TransferReturn_TypeDef last_err = i2cTransferDone;
  // i2c_bus_scan()
  for (uint8_t addr = 0x08U; addr <= 0x77U; addr++) {
    uint8_t dummy = 0;
    I2C_TransferReturn_TypeDef ret = i2c_read(addr, &dummy, 1);
    if (ret == i2cTransferDone) {
      app_log("  -> FOUND I2C device at 0x%02X (%s)\r\n", addr, i2c_guess_sensor_name(addr));
      found_cnt++;
    } else {
      last_err = ret;
    }
  }

  if (found_cnt == 0U) {
    app_log("  -> No I2C device found on PB00/PB01 (last_ret=%d: -1=NACK, -2=BusErr, -3=ArbLost, 1=Timeout)\r\n",
            (int)last_err);
  } else {
    app_log("  -> Total: %u I2C device(s) found.\r\n", found_cnt);
  }
  app_log("------------------------------------------------\r\n");
}
