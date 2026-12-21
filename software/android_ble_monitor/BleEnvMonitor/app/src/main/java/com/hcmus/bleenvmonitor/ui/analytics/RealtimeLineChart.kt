package com.hcmus.bleenvmonitor.ui.analytics

import android.graphics.Color as AndroidColor
import android.view.ViewGroup
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.viewinterop.AndroidView
import com.github.mikephil.charting.charts.LineChart
import com.github.mikephil.charting.components.LimitLine
import com.github.mikephil.charting.components.XAxis
import com.github.mikephil.charting.data.Entry
import com.github.mikephil.charting.data.LineData
import com.github.mikephil.charting.data.LineDataSet
import com.hcmus.bleenvmonitor.domain.model.SensorPacket

enum class ChartMetricMode(val label: String) {
    TEMP_DUAL("Nhiệt độ (°C)"),
    HUMIDITY("Độ ẩm (%RH)"),
    PRESSURE("Áp suất (hPa)")
}

private const val COLOR_TEXT = 0xFF94A3B8.toInt()
private const val COLOR_LEGEND = 0xFFF8FAFC.toInt()
private const val COLOR_GRID = 0xFF334155.toInt()
private const val COLOR_EMERALD = 0xFF10B981.toInt()
private const val COLOR_AMBER = 0xFFF59E0B.toInt()
private const val COLOR_SKY = 0xFF38BDF8.toInt()
private const val COLOR_RED = 0xFFEF4444.toInt()

/**
 * Zero-flicker 60fps MPAndroidChart wrapper updating datasets in-place without recreating View.
 */
@Composable
fun RealtimeLineChart(
    samples: List<SensorPacket>,
    mode: ChartMetricMode,
    highTempThresholdC: Float,
    modifier: Modifier = Modifier
) {
    AndroidView(
        modifier = modifier,
        factory = { context ->
            LineChart(context).apply {
                layoutParams = ViewGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
                setBackgroundColor(AndroidColor.TRANSPARENT)
                description.isEnabled = false
                setTouchEnabled(true)
                isDragEnabled = true
                setScaleEnabled(true)
                setPinchZoom(true)
                setNoDataText("Đang chờ gói tin BLE 0x02FF (hoặc bật Sim Mode ở Dashboard)...")
                setNoDataTextColor(COLOR_TEXT)

                legend.apply {
                    textColor = COLOR_LEGEND
                    textSize = 11f
                }

                xAxis.apply {
                    position = XAxis.XAxisPosition.BOTTOM
                    textColor = COLOR_TEXT
                    gridColor = COLOR_GRID
                    setDrawAxisLine(false)
                    granularity = 1f
                }

                axisLeft.apply {
                    textColor = COLOR_TEXT
                    gridColor = COLOR_GRID
                    setDrawAxisLine(false)
                }

                axisRight.isEnabled = false
            }
        },
        update = { chart ->
            chart.axisLeft.removeAllLimitLines()

            if (samples.isEmpty()) {
                chart.clear()
                chart.invalidate()
                return@AndroidView
            }

            val lineData = when (mode) {
                ChartMetricMode.TEMP_DUAL -> {
                    val ahtEntries = samples.mapIndexed { idx, s -> Entry(idx.toFloat(), s.ahtTempC) }
                    val bmpEntries = samples.mapIndexed { idx, s -> Entry(idx.toFloat(), s.bmpTempC) }

                    val ahtSet = buildDataSet(ahtEntries, "AHT20 (I2C °C)", COLOR_EMERALD, filled = true)
                    val bmpSet = buildDataSet(bmpEntries, "BMP280 (SPI °C)", COLOR_AMBER, filled = false).apply {
                        enableDashedLine(12f, 8f, 0f)
                    }

                    chart.axisLeft.addLimitLine(
                        LimitLine(highTempThresholdC, "Cảnh báo ${"%.1f".format(highTempThresholdC)}°C").apply {
                            lineColor = COLOR_RED
                            lineWidth = 1.3f
                            enableDashedLine(10f, 6f, 0f)
                            textColor = COLOR_RED
                            textSize = 9.5f
                        }
                    )
                    LineData(ahtSet, bmpSet)
                }

                ChartMetricMode.HUMIDITY -> {
                    val humEntries = samples.mapIndexed { idx, s -> Entry(idx.toFloat(), s.ahtHumPct) }
                    val humSet = buildDataSet(humEntries, "Độ ẩm AHT20 (%RH)", COLOR_EMERALD, filled = true)

                    listOf(45f to "Min tối ưu 45%", 65f to "Max tối ưu 65%").forEach { (lvl, lbl) ->
                        chart.axisLeft.addLimitLine(
                            LimitLine(lvl, lbl).apply {
                                lineColor = COLOR_AMBER
                                lineWidth = 1.1f
                                enableDashedLine(8f, 6f, 0f)
                                textColor = COLOR_AMBER
                                textSize = 9f
                            }
                        )
                    }
                    LineData(humSet)
                }

                ChartMetricMode.PRESSURE -> {
                    val pressEntries = samples.mapIndexed { idx, s -> Entry(idx.toFloat(), s.bmpPressHpa) }
                    val pressSet = buildDataSet(pressEntries, "Áp suất BMP280 (hPa)", COLOR_SKY, filled = true)
                    LineData(pressSet)
                }
            }

            chart.data = lineData
            chart.notifyDataSetChanged()
            chart.invalidate()
        }
    )
}

private fun buildDataSet(
    entries: List<Entry>,
    label: String,
    color: Int,
    filled: Boolean
): LineDataSet {
    return LineDataSet(entries, label).apply {
        this.color = color
        lineWidth = 2.2f
        setDrawCircles(entries.size <= 20)
        circleRadius = 2.6f
        setCircleColor(color)
        setDrawValues(false)
        mode = LineDataSet.Mode.CUBIC_BEZIER
        cubicIntensity = 0.15f
        setDrawFilled(filled)
        if (filled) {
            fillColor = color
            fillAlpha = 36
        }
    }
}
