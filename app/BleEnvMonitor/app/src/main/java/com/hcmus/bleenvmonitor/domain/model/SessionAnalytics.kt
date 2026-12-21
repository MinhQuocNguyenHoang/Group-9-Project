package com.hcmus.bleenvmonitor.domain.model

enum class TrendDirection {
    RISING,
    FALLING,
    STABLE
}

enum class ComfortLevel {
    OPTIMAL,      // Temp 20..28°C & Hum 45..65%
    MODERATE,     // Dry/Humid or Temp 28..35°C
    HIGH_TEMP     // Temp > threshold (default 35°C)
}

data class MetricStats(
    val min: Float = 0f,
    val max: Float = 0f,
    val mean: Float = 0f,
    val stdDev: Float = 0f,
    val trend: TrendDirection = TrendDirection.STABLE
)

data class SessionAnalytics(
    val sampleCount: Int = 0,
    val tempStats: MetricStats = MetricStats(),
    val humStats: MetricStats = MetricStats(),
    val pressStats: MetricStats = MetricStats(),
    val latestDewPointC: Float = 0f,
    val latestAltitudeM: Float = 0f,
    val latestDeltaTempC: Float = 0f,
    val comfortLevel: ComfortLevel = ComfortLevel.OPTIMAL
)
