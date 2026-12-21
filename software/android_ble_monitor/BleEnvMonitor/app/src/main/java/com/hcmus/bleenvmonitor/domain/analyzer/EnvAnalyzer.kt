package com.hcmus.bleenvmonitor.domain.analyzer

import com.hcmus.bleenvmonitor.domain.model.ComfortLevel
import com.hcmus.bleenvmonitor.domain.model.MetricStats
import com.hcmus.bleenvmonitor.domain.model.SensorPacket
import com.hcmus.bleenvmonitor.domain.model.SessionAnalytics
import com.hcmus.bleenvmonitor.domain.model.TrendDirection
import kotlin.math.ln
import kotlin.math.pow
import kotlin.math.sqrt

/**
 * Pure-Kotlin environment analytics engine matching PC C App metrics:
 * Min/Max/Mean/StdDev/Trend, Dew Point (Magnus), Barometric Altitude, and Cross-Sensor Delta T.
 */
object EnvAnalyzer {

    private const val SEA_LEVEL_HPA = 1013.25
    private const val MAGNUS_B = 17.625
    private const val MAGNUS_C = 243.04

    fun calculateAltitudeM(pressureHpa: Float): Float {
        if (pressureHpa <= 0f) return 0f
        return (44330.0 * (1.0 - (pressureHpa / SEA_LEVEL_HPA).pow(0.1903))).toFloat()
    }

    fun calculateDewPointC(tempC: Float, humidityPct: Float): Float {
        val rh = humidityPct.coerceIn(1f, 100f).toDouble()
        val gamma = ln(rh / 100.0) + (MAGNUS_B * tempC) / (MAGNUS_C + tempC)
        return ((MAGNUS_C * gamma) / (MAGNUS_B - gamma)).toFloat()
    }

    fun evaluateComfort(tempC: Float, humidityPct: Float, highTempThresholdC: Float = 35.0f): ComfortLevel {
        if (tempC > highTempThresholdC) return ComfortLevel.HIGH_TEMP
        if (tempC in 20.0f..28.0f && humidityPct in 45.0f..65.0f) return ComfortLevel.OPTIMAL
        return ComfortLevel.MODERATE
    }

    fun analyze(samples: List<SensorPacket>, highTempThresholdC: Float = 35.0f): SessionAnalytics {
        if (samples.isEmpty()) return SessionAnalytics()
        val latest = samples.last()
        return SessionAnalytics(
            sampleCount = samples.size,
            tempStats = computeMetricStats(samples.map { it.ahtTempC }, stableEpsilon = 0.2f),
            humStats = computeMetricStats(samples.map { it.ahtHumPct }, stableEpsilon = 0.5f),
            pressStats = computeMetricStats(samples.map { it.bmpPressHpa }, stableEpsilon = 0.2f),
            latestDewPointC = latest.dewPointC,
            latestAltitudeM = latest.altitudeM,
            latestDeltaTempC = latest.deltaTempC,
            comfortLevel = evaluateComfort(latest.ahtTempC, latest.ahtHumPct, highTempThresholdC)
        )
    }

    private fun computeMetricStats(values: List<Float>, stableEpsilon: Float): MetricStats {
        val min = values.min()
        val max = values.max()
        val mean = values.average().toFloat()
        val variance = values.map { (it - mean) * (it - mean) }.average()
        val stdDev = sqrt(variance).toFloat()

        val trend = if (values.size >= 10) {
            val headAvg = values.take(5).average()
            val tailAvg = values.takeLast(5).average()
            val diff = tailAvg - headAvg
            when {
                diff > stableEpsilon -> TrendDirection.RISING
                diff < -stableEpsilon -> TrendDirection.FALLING
                else -> TrendDirection.STABLE
            }
        } else {
            TrendDirection.STABLE
        }

        return MetricStats(min = min, max = max, mean = mean, stdDev = stdDev, trend = trend)
    }
}
