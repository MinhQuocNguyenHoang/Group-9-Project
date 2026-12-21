package com.hcmus.bleenvmonitor.data.ble

import com.hcmus.bleenvmonitor.domain.analyzer.EnvAnalyzer
import com.hcmus.bleenvmonitor.domain.model.SensorPacket
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Decodes Silicon Labs EFR32xG21 Manufacturer Specific Data (Company ID: 0x02FF).
 * Firmware layout (8 bytes Little-Endian):
 *   Byte[0..1]: AHT_T (int16_t, x100 -> °C)
 *   Byte[2..3]: AHT_H (uint16_t, x100 -> %RH)
 *   Byte[4..5]: BMP_P (uint16_t, x10 -> hPa)
 *   Byte[6..7]: BMP_T (int16_t, x100 -> °C)
 */
object PacketParser {

    const val COMPANY_ID_SILABS: Int = 0x02FF
    const val EXPECTED_PAYLOAD_LEN: Int = 8

    fun parse(
        payload: ByteArray,
        deviceName: String,
        macAddress: String,
        rssi: Int,
        timestampMs: Long = System.currentTimeMillis()
    ): SensorPacket? {
        if (payload.size < EXPECTED_PAYLOAD_LEN) return null

        val buf = ByteBuffer.wrap(payload, 0, EXPECTED_PAYLOAD_LEN).order(ByteOrder.LITTLE_ENDIAN)
        val ahtTempRaw = buf.short.toInt()             // signed int16
        val ahtHumRaw = buf.short.toInt() and 0xFFFF   // unsigned uint16
        val bmpPressRaw = buf.short.toInt() and 0xFFFF // unsigned uint16
        val bmpTempRaw = buf.short.toInt()             // signed int16

        val ahtTempC = ahtTempRaw / 100.0f
        val ahtHumPct = ahtHumRaw / 100.0f
        val bmpPressHpa = bmpPressRaw / 10.0f
        val bmpTempC = bmpTempRaw / 100.0f

        return SensorPacket(
            timestampMs = timestampMs,
            deviceName = deviceName.ifBlank { "EFR32_ENV" },
            macAddress = macAddress,
            rssi = rssi,
            ahtTempC = ahtTempC,
            ahtHumPct = ahtHumPct,
            bmpPressHpa = bmpPressHpa,
            bmpTempC = bmpTempC,
            altitudeM = EnvAnalyzer.calculateAltitudeM(bmpPressHpa),
            dewPointC = EnvAnalyzer.calculateDewPointC(ahtTempC, ahtHumPct)
        )
    }

    fun toHexString(bytes: ByteArray?): String {
        if (bytes == null || bytes.isEmpty()) return "--"
        return bytes.joinToString(" ") { "%02X".format(it) }
    }
}
