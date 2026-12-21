package com.hcmus.bleenvmonitor.ui.analytics

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.hcmus.bleenvmonitor.domain.model.ComfortLevel
import com.hcmus.bleenvmonitor.domain.model.ConnectionStatus
import com.hcmus.bleenvmonitor.domain.model.MetricStats
import com.hcmus.bleenvmonitor.domain.model.TrendDirection
import com.hcmus.bleenvmonitor.ui.theme.AmberModerate
import com.hcmus.bleenvmonitor.ui.theme.EmeraldAccent
import com.hcmus.bleenvmonitor.ui.theme.RedAlert
import com.hcmus.bleenvmonitor.ui.theme.SkyPressureAccent
import com.hcmus.bleenvmonitor.ui.theme.SlateSurface
import com.hcmus.bleenvmonitor.ui.theme.TextSecondary

@Composable
fun AnalyticsScreen(viewModel: AnalyticsViewModel) {
    val devices by viewModel.connectedDevices.collectAsState()
    val selectedMac by viewModel.selectedDeviceMac.collectAsState()
    val samples by viewModel.liveSamples.collectAsState()
    val stats by viewModel.analytics.collectAsState()
    val thresholdC by viewModel.highTempThresholdC.collectAsState()
    val sessionId by viewModel.sessionId.collectAsState()
    var chartMode by remember { mutableStateOf(ChartMetricMode.TEMP_DUAL) }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        // Header + New Session button
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text("Đồ thị & Phân tích Phiên", style = MaterialTheme.typography.titleMedium)
                Text(
                    text = "$sessionId • ${samples.size}/60 mẫu của thiết bị đang chọn",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary
                )
            }
            OutlinedButton(onClick = viewModel::startNewSession) {
                Text("Phiên mới")
            }
        }

        // Multi-Device Switcher Chips (switches chart & analytics instantly with preserved history!)
        if (devices.isNotEmpty()) {
            LazyRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                items(devices, key = { it.latestPacket?.macAddress ?: "" }) { dev ->
                    val pkt = dev.latestPacket ?: return@items
                    val isSelected = selectedMac != null && selectedMac.equals(pkt.macAddress, ignoreCase = true)
                    val dot = if (dev.status == ConnectionStatus.ONLINE) "●" else "○"
                    FilterChip(
                        selected = isSelected,
                        onClick = { viewModel.selectDevice(pkt.macAddress) },
                        label = { Text("$dot ${pkt.deviceName}") }
                    )
                }
            }
        }

        // Metric Mode Switcher Chips
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
            ChartMetricMode.entries.forEach { mode ->
                FilterChip(
                    selected = chartMode == mode,
                    onClick = { chartMode = mode },
                    label = { Text(mode.label) }
                )
            }
        }

        // Real-time 60-sample MPAndroidChart Card
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            RealtimeLineChart(
                samples = samples,
                mode = chartMode,
                highTempThresholdC = thresholdC,
                modifier = Modifier
                    .fillMaxWidth()
                    .height(250.dp)
                    .padding(10.dp)
            )
        }

        // Comfort Evaluation Banner
        val (comfortLabel, comfortColor) = when (stats.comfortLevel) {
            ComfortLevel.OPTIMAL -> "Môi trường TỐI ƯU (20–28°C & 45–65%RH)" to EmeraldAccent
            ComfortLevel.MODERATE -> "Môi trường TRUNG BÌNH (Khô / Ẩm hoặc Hơi nóng)" to AmberModerate
            ComfortLevel.HIGH_TEMP -> "CẢNH BÁO NHIỆT ĐỘ CAO (> ${"%.1f".format(thresholdC)}°C)" to RedAlert
        }
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Text(comfortLabel, color = comfortColor, fontWeight = FontWeight.Bold)
                Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
                    Text(
                        "Điểm sương: %.2f °C".format(stats.latestDewPointC),
                        style = MaterialTheme.typography.bodySmall
                    )
                    Text(
                        "Độ cao: %.1f m".format(stats.latestAltitudeM),
                        style = MaterialTheme.typography.bodySmall,
                        color = SkyPressureAccent
                    )
                    Text(
                        "ΔT(I2C-SPI): %.2f °C".format(stats.latestDeltaTempC),
                        style = MaterialTheme.typography.bodySmall,
                        color = TextSecondary
                    )
                }
            }
        }

        // Session Statistics Card
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Thống kê phiên đo (EnvAnalyzer)", style = MaterialTheme.typography.titleSmall)
                StatMetricRow("Nhiệt độ AHT20 (°C)", stats.tempStats)
                HorizontalDivider(color = TextSecondary.copy(alpha = 0.2f))
                StatMetricRow("Độ ẩm AHT20 (%RH)", stats.humStats)
                HorizontalDivider(color = TextSecondary.copy(alpha = 0.2f))
                StatMetricRow("Áp suất BMP280 (hPa)", stats.pressStats)
            }
        }
    }
}

@Composable
private fun StatMetricRow(title: String, m: MetricStats) {
    val trendSymbol = when (m.trend) {
        TrendDirection.RISING -> "↑ Tăng"
        TrendDirection.FALLING -> "↓ Giảm"
        TrendDirection.STABLE -> "→ Ổn định"
    }
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Row(horizontalArrangement = Arrangement.SpaceBetween, modifier = Modifier.fillMaxWidth()) {
            Text(title, style = MaterialTheme.typography.labelMedium, color = TextSecondary)
            Text(trendSymbol, style = MaterialTheme.typography.labelMedium, color = EmeraldAccent)
        }
        Text(
            text = "Min: %.2f   •   Mean: %.2f   •   Max: %.2f   •   σ: %.2f".format(
                m.min, m.mean, m.max, m.stdDev
            ),
            style = MaterialTheme.typography.bodySmall
        )
    }
}
