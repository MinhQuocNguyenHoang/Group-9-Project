package com.hcmus.bleenvmonitor.data.ble

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class PacketParserTest {

    private fun buildFirmwarePayload(
        ahtTempX100: Short,
        ahtHumX100: Int,
        bmpPressX10: Int,
        bmpTempX100: Short
    ): ByteArray {
        return ByteBuffer.allocate(8)
            .order(ByteOrder.LITTLE_ENDIAN)
            .putShort(ahtTempX100)
            .putShort((ahtHumX100 and 0xFFFF).toShort())
            .putShort((bmpPressX10 and 0xFFFF).toShort())
            .putShort(bmpTempX100)
            .array()
    }

    @Test
    fun `parse standard EFR32xG21 payload matches firmware scaling`() {
        val raw = byteArrayOf(
            0x27, 0x0B,
            0xA4.toByte(), 0x1A,
            0x94.toByte(), 0x27,
            0x36, 0x0B
        )

        val packet = PacketParser.parse(
            payload = raw,
            deviceName = "Nhom9_Node3",
            macAddress = "AA:BB:CC:DD:EE:FF",
            rssi = -58,
            timestampMs = 1700000000000L
        )

        assertNotNull(packet)
        packet!!
        assertEquals("Nhom9_Node3", packet.deviceName)
        assertEquals("AA:BB:CC:DD:EE:FF", packet.macAddress)
        assertEquals(-58, packet.rssi)
        assertEquals(28.55f, packet.ahtTempC, 0.001f)
        assertEquals(68.20f, packet.ahtHumPct, 0.001f)
        assertEquals(1013.2f, packet.bmpPressHpa, 0.01f)
        assertEquals(28.70f, packet.bmpTempC, 0.001f)
        assertEquals(0.15f, packet.deltaTempC, 0.001f)
        assertEquals(0.4f, packet.altitudeM, 1.0f)
        assertEquals(22.1f, packet.dewPointC, 0.3f)
    }

    @Test
    fun `parse negative int16 temperature and unsigned uint16 above 32767`() {
        val raw = buildFirmwarePayload(
            ahtTempX100 = -1234,
            ahtHumX100 = 9550,
            bmpPressX10 = 40000,
            bmpTempX100 = -1210
        )

        val packet = PacketParser.parse(raw, "", "11:22:33:44:55:66", -70)
        assertNotNull(packet)
        packet!!
        assertEquals("EFR32_ENV", packet.deviceName)
        assertEquals(-12.34f, packet.ahtTempC, 0.001f)
        assertEquals(95.50f, packet.ahtHumPct, 0.001f)
        assertEquals(4000.0f, packet.bmpPressHpa, 0.01f)
        assertEquals(-12.10f, packet.bmpTempC, 0.001f)
    }

    @Test
    fun `parse truncated payload returns null safely`() {
        val truncated = byteArrayOf(0x27, 0x0B, 0x10, 0x20, 0x30)
        val result = PacketParser.parse(truncated, "Nhom9_Node3", "AA:BB:CC:DD:EE:FF", -60)
        assertNull(result)
    }

    @Test
    fun `toHexString formats bytes cleanly`() {
        assertEquals("--", PacketParser.toHexString(null))
        assertEquals("--", PacketParser.toHexString(byteArrayOf()))
        assertEquals("FF 02 27 0B", PacketParser.toHexString(byteArrayOf(-1, 2, 0x27, 0x0B)))
    }
}
