package com.hcmus.bleenvmonitor.ui.dashboard

import android.bluetooth.BluetoothAdapter
import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.hcmus.bleenvmonitor.domain.model.ActiveDeviceState
import com.hcmus.bleenvmonitor.domain.model.ConnectionStatus
import com.hcmus.bleenvmonitor.ui.components.ArcGaugeCard
import com.hcmus.bleenvmonitor.ui.theme.AmberModerate
import com.hcmus.bleenvmonitor.ui.theme.EmeraldAccent
import com.hcmus.bleenvmonitor.ui.theme.RedAlert
import com.hcmus.bleenvmonitor.ui.theme.SkyPressureAccent
import com.hcmus.bleenvmonitor.ui.theme.SlateBackground
import com.hcmus.bleenvmonitor.ui.theme.SlateSurface
import com.hcmus.bleenvmonitor.ui.theme.TextSecondary
import kotlinx.coroutines.delay

@Composable
fun DashboardScreen(viewModel: DashboardViewModel) {
    val context = LocalContext.current
    val devices by viewModel.connectedDevices.collectAsState()
    val selectedMac by viewModel.selectedDeviceMac.collectAsState()
    val deviceState by viewModel.activeDevice.collectAsState()
    val isScanning by viewModel.isScanning.collectAsState()
    val scanMsg by viewModel.scanStatusMessage.collectAsState()
    val thresholdC by viewModel.highTempThresholdC.collectAsState()
    val alertEnabled by viewModel.alertEnabled.collectAsState()
    val isBgRunning by viewModel.isBackgroundRunning.collectAsState()
    val isSimRunning by viewModel.isSimRunning.collectAsState()
    val isSimSpike by viewModel.isSimSpike.collectAsState()

    val enableBtLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) {
        if (viewModel.isBluetoothEnabled()) viewModel.toggleScan(true)
    }

    var nowMs by remember { mutableLongStateOf(System.currentTimeMillis()) }
    LaunchedEffect(Unit) {
        while (true) {
            delay(1_000L)
            nowMs = System.currentTimeMillis()
        }
    }

    val onlineCount = devices.count { it.status == ConnectionStatus.ONLINE }
    val hasOffline = devices.any { it.status == ConnectionStatus.OFFLINE }
    val packet = deviceState.latestPacket
    val isOnline = deviceState.status == ConnectionStatus.ONLINE
    val secondsAgo = if (deviceState.lastSeenMs > 0L) {
        ((nowMs - deviceState.lastSeenMs) / 1000L).coerceAtLeast(0L)
    } else null

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        // 1. Blinker Multi-Device Hub Card
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = "Thiết bị IoT đang kết nối ($onlineCount/${devices.size})",
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.Bold
                        )
                        Text(
                            text = if (devices.isEmpty()) {
                                "Tự động phát hiện mọi kit BLE (0x02FF) xung quanh"
                            } else {
                                "Chạm vào thẻ thiết bị để xem đồng hồ & đồ thị riêng"
                            },
                            style = MaterialTheme.typography.labelSmall,
                            color = TextSecondary
                        )
                    }
                    if (hasOffline) {
                        TextButton(onClick = viewModel::removeOfflineDevices) {
                            Text("Dọn Offline", style = MaterialTheme.typography.labelSmall)
                        }
                    }
                    Switch(
                        checked = isScanning,
                        onCheckedChange = { enable ->
                            if (enable && !viewModel.isBluetoothEnabled()) {
                                enableBtLauncher.launch(Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE))
                            } else {
                                viewModel.toggleScan(enable)
                            }
                        }
                    )
                }

                if (devices.isEmpty()) {
                    Card(
                        colors = CardDefaults.cardColors(containerColor = SlateBackground),
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text(
                            text = "Chưa có thiết bị nào được kết nối. Hãy sang Tab Radar để chọn bấm «Kết nối» vào board EFR32 của bạn (nhớ bật Bluetooth) hoặc bật Sim Mode bên dưới.",
                            style = MaterialTheme.typography.bodySmall,
                            color = TextSecondary,
                            modifier = Modifier.padding(12.dp)
                        )
                    }
                } else {
                    LazyRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        items(devices, key = { it.latestPacket?.macAddress ?: "" }) { dev ->
                            val devMac = dev.latestPacket?.macAddress ?: return@items
                            val isSelected = selectedMac != null && selectedMac.equals(devMac, ignoreCase = true)
                            BlinkerDeviceChipCard(
                                dev = dev,
                                isSelected = isSelected,
                                onClick = { viewModel.selectDevice(devMac) }
                            )
                        }
                    }
                }

                // Selected Device Live Status Bar + Quick Disconnect
                if (packet != null) {
                    HorizontalDivider(color = TextSecondary.copy(alpha = 0.18f))
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = "Đang xem: ${packet.deviceName}",
                                style = MaterialTheme.typography.labelMedium,
                                color = SkyPressureAccent,
                                fontWeight = FontWeight.Bold
                            )
                            Text(
                                text = if (isOnline) "● ONLINE • ${secondsAgo ?: 0}s trước • ${packet.macAddress}"
                                else "○ OFFLINE (${secondsAgo ?: 0}s) • ${packet.macAddress}",
                                color = if (isOnline) EmeraldAccent else RedAlert,
                                style = MaterialTheme.typography.labelSmall
                            )
                        }
                        TextButton(onClick = { viewModel.disconnectDevice(packet.macAddress) }) {
                            Text("Ngắt kết nối", color = RedAlert, style = MaterialTheme.typography.labelSmall)
                        }
                    }
                }

                if (scanMsg != null && !isSimRunning) {
                    Text(scanMsg!!, style = MaterialTheme.typography.bodySmall, color = AmberModerate)
                }
            }
        }

        // 2. Blinker Semi-Circular Arc Gauges (AHT20 Temperature & Humidity)
        val tempVal = packet?.ahtTempC
        val isOverTemp = tempVal != null && tempVal > thresholdC
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), modifier = Modifier.fillMaxWidth()) {
            ArcGaugeCard(
                title = "Nhiệt độ AHT20 (I2C)",
                valueText = tempVal?.let { "%.1f°C".format(it) } ?: "-- °C",
                subtitle = if (isOverTemp) "VƯỢT NGƯỠNG!" else "Ngưỡng: ${"%.1f".format(thresholdC)}°C",
                progress = ((tempVal ?: 0f) / 50f),
                accentColor = if (isOverTemp) RedAlert else AmberModerate,
                modifier = Modifier.weight(1f)
            )
            ArcGaugeCard(
                title = "Độ ẩm AHT20 (I2C)",
                valueText = packet?.let { "%.1f%%".format(it.ahtHumPct) } ?: "-- %",
                subtitle = "Tối ưu: 45–65 %RH",
                progress = ((packet?.ahtHumPct ?: 0f) / 100f),
                accentColor = EmeraldAccent,
                modifier = Modifier.weight(1f)
            )
        }

        // 3. Secondary BMP280 SPI Tiles + Cross-Sensor Metrics
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), modifier = Modifier.fillMaxWidth()) {
            MetricTileCard(
                title = "Áp suất BMP280 (SPI)",
                value = packet?.let { "%.1f hPa".format(it.bmpPressHpa) } ?: "-- hPa",
                subLine1 = packet?.let { "Độ cao: %.1f m".format(it.altitudeM) } ?: "Độ cao: -- m",
                subLine2 = "USART2 • CSB=PD02",
                accent = SkyPressureAccent,
                modifier = Modifier.weight(1f)
            )
            MetricTileCard(
                title = "Nhiệt độ BMP280 (SPI)",
                value = packet?.let { "%.2f °C".format(it.bmpTempC) } ?: "-- °C",
                subLine1 = packet?.let { "ΔT(I2C-SPI): %.2f °C".format(it.deltaTempC) } ?: "ΔT: -- °C",
                subLine2 = packet?.let { "Điểm sương: %.1f °C".format(it.dewPointC) } ?: "Điểm sương: --",
                accent = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.weight(1f)
            )
        }

        // 4. Blinker Control & System Card
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("Điều khiển & Chế độ Vận hành", style = MaterialTheme.typography.titleSmall)

                Column {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween
                    ) {
                        Text("Ngưỡng cảnh báo nhiệt độ cao", style = MaterialTheme.typography.bodySmall)
                        Text(
                            "%.1f °C".format(thresholdC),
                            style = MaterialTheme.typography.bodySmall,
                            color = RedAlert,
                            fontWeight = FontWeight.Bold
                        )
                    }
                    Slider(
                        value = thresholdC,
                        onValueChange = viewModel::setThreshold,
                        valueRange = 25f..50f
                    )
                }

                HorizontalDivider(color = TextSecondary.copy(alpha = 0.2f))

                SettingToggleRow(
                    title = "Rung cảnh báo khi vượt ngưỡng",
                    subtitle = "Rung kép có cooldown 10 giây",
                    checked = alertEnabled,
                    onCheckedChange = viewModel::setAlertEnabled
                )

                SettingToggleRow(
                    title = "Chạy nền (Foreground Service)",
                    subtitle = "Giữ quét đa thiết bị & lưu Room DB khi tắt màn hình",
                    checked = isBgRunning,
                    onCheckedChange = { viewModel.toggleBackgroundService(context, it) }
                )

                SettingToggleRow(
                    title = "Chế độ Giả lập Đa thiết bị (Sim Mode)",
                    subtitle = "Phát đồng thời 3 node BLE (ENV_Node_01..03)",
                    checked = isSimRunning,
                    onCheckedChange = viewModel::toggleSimulator
                )

                if (isSimRunning) {
                    OutlinedButton(
                        onClick = { viewModel.toggleSimSpike(!isSimSpike) },
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        Text(
                            if (isSimSpike) "Tắt giả lập Quá nhiệt trên ENV_Node_01"
                            else "Test giả lập Quá nhiệt (37.4°C + Rung)"
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun BlinkerDeviceChipCard(
    dev: ActiveDeviceState,
    isSelected: Boolean,
    onClick: () -> Unit
) {
    val pkt = dev.latestPacket ?: return
    val online = dev.status == ConnectionStatus.ONLINE
    val borderColor = when {
        isSelected && online -> EmeraldAccent
        isSelected -> SkyPressureAccent
        else -> TextSecondary.copy(alpha = 0.25f)
    }

    Card(
        colors = CardDefaults.cardColors(
            containerColor = if (isSelected) SlateBackground else SlateSurface
        ),
        border = BorderStroke(if (isSelected) 2.dp else 1.dp, borderColor),
        modifier = Modifier
            .widthIn(min = 155.dp)
            .clickable(onClick = onClick)
    ) {
        Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(3.dp)) {
            Row(
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.fillMaxWidth()
            ) {
                Text(
                    text = if (online) "● ${pkt.deviceName}" else "○ ${pkt.deviceName}",
                    color = if (online) EmeraldAccent else RedAlert,
                    style = MaterialTheme.typography.labelLarge,
                    fontWeight = FontWeight.Bold
                )
            }
            Text(
                text = "%.1f°C • %.0f%% • ${pkt.rssi} dBm".format(pkt.ahtTempC, pkt.ahtHumPct),
                style = MaterialTheme.typography.bodySmall
            )
            Text(
                text = pkt.macAddress,
                style = MaterialTheme.typography.labelSmall,
                color = TextSecondary
            )
        }
    }
}

@Composable
private fun MetricTileCard(
    title: String,
    value: String,
    subLine1: String,
    subLine2: String,
    accent: Color,
    modifier: Modifier = Modifier
) {
    Card(
        colors = CardDefaults.cardColors(containerColor = SlateSurface),
        modifier = modifier
    ) {
        Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            Text(text = title, style = MaterialTheme.typography.labelMedium, color = TextSecondary)
            Text(
                text = value,
                style = MaterialTheme.typography.titleLarge,
                fontWeight = FontWeight.Bold,
                color = accent
            )
            Text(text = subLine1, style = MaterialTheme.typography.bodySmall)
            Text(text = subLine2, style = MaterialTheme.typography.labelSmall, color = TextSecondary)
        }
    }
}

@Composable
private fun SettingToggleRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyMedium)
            Text(subtitle, style = MaterialTheme.typography.labelSmall, color = TextSecondary)
        }
        Switch(checked = checked, onCheckedChange = onCheckedChange)
    }
}
