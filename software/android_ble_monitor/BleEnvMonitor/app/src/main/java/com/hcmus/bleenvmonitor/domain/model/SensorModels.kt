package com.hcmus.bleenvmonitor.domain.model

import kotlin.math.abs

/**
 * Decoded sensor payload from EFR32xG21 BLE Advertisement (Company ID: 0x02FF).
 * Matches firmware bt_soc_empty/services/ble/custom_adv.c (8-byte Little-Endian).
 */
data class SensorPacket(
    val timestampMs: Long,
    val deviceName: String,
    val macAddress: String,
    val rssi: Int,
    val ahtTempC: Float,     // AHT20 (I2C0): Byte[0..1] int16 / 100f
    val ahtHumPct: Float,    // AHT20 (I2C0): Byte[2..3] uint16 / 100f
    val bmpPressHpa: Float,  // BMP280 (SPI): Byte[4..5] uint16 / 10f
    val bmpTempC: Float,     // BMP280 (SPI): Byte[6..7] int16 / 100f
    val altitudeM: Float,    // Derived from bmpPressHpa
    val dewPointC: Float     // Derived via Magnus formula (ahtTempC, ahtHumPct)
) {
    val deltaTempC: Float
        get() = abs(ahtTempC - bmpTempC)
}

/**
 * Represents any BLE peripheral detected by BleScannerManager (Tab 3 Radar).
 */
data class RadarDevice(
    val macAddress: String,
    val name: String,
    val rssi: Int,
    val isEnvBoard: Boolean,          // true if Manufacturer Data has Company ID 0x02FF
    val rawManufacturerHex: String,
    val lastSeenMs: Long
)

enum class ConnectionStatus {
    ONLINE,   // Received 0x02FF packet within HEARTBEAT_TIMEOUT_MS (5s)
    OFFLINE   // No packet received within timeout
}

data class ActiveDeviceState(
    val status: ConnectionStatus = ConnectionStatus.OFFLINE,
    val latestPacket: SensorPacket? = null,
    val lastSeenMs: Long = 0L
)
