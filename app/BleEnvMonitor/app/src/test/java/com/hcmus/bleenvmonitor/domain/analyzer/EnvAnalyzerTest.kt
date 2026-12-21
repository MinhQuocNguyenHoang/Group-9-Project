package com.hcmus.bleenvmonitor.domain.analyzer

import com.hcmus.bleenvmonitor.domain.model.ComfortLevel
import com.hcmus.bleenvmonitor.domain.model.SensorPacket
import com.hcmus.bleenvmonitor.domain.model.TrendDirection
import org.junit.Assert.assertEquals
import org.junit.Test

class EnvAnalyzerTest {

    private fun sample(temp: Float, hum: Float = 55f, press: Float = 1012f): SensorPacket {
        return SensorPacket(
            timestampMs = 1_000L,
            deviceName = "Nhom9_Node3",
            macAddress = "AA:BB:CC:DD:EE:FF",
            rssi = -55,
            ahtTempC = temp,
            ahtHumPct = hum,
            bmpPressHpa = press,
            bmpTempC = temp + 0.12f,
            altitudeM = EnvAnalyzer.calculateAltitudeM(press),
            dewPointC = EnvAnalyzer.calculateDewPointC(temp, hum)
        )
    }

    @Test
    fun `analyze empty list returns safe defaults`() {
        val res = EnvAnalyzer.analyze(emptyList())
        assertEquals(0, res.sampleCount)
        assertEquals(TrendDirection.STABLE, res.tempStats.trend)
    }

    @Test
    fun `analyze detects rising trend and computes min max mean stdDev`() {
        val temps = listOf(25.0f, 25.1f, 25.2f, 25.1f, 25.3f, 26.0f, 26.4f, 26.8f, 27.1f, 27.5f)
        val samples = temps.map { sample(temp = it, hum = 55f) }

        val res = EnvAnalyzer.analyze(samples, highTempThresholdC = 35f)
        assertEquals(10, res.sampleCount)
        assertEquals(25.0f, res.tempStats.min, 0.001f)
        assertEquals(27.5f, res.tempStats.max, 0.001f)
        assertEquals(25.95f, res.tempStats.mean, 0.01f)
        assertEquals(TrendDirection.RISING, res.tempStats.trend)
        assertEquals(ComfortLevel.OPTIMAL, res.comfortLevel)
    }

    @Test
    fun `evaluateComfort classifies optimal moderate and high temp alert`() {
        assertEquals(ComfortLevel.OPTIMAL, EnvAnalyzer.evaluateComfort(26.0f, 55.0f, 35.0f))
        assertEquals(ComfortLevel.MODERATE, EnvAnalyzer.evaluateComfort(26.0f, 78.0f, 35.0f))
        assertEquals(ComfortLevel.MODERATE, EnvAnalyzer.evaluateComfort(31.0f, 55.0f, 35.0f))
        assertEquals(ComfortLevel.HIGH_TEMP, EnvAnalyzer.evaluateComfort(35.5f, 55.0f, 35.0f))
    }
}
