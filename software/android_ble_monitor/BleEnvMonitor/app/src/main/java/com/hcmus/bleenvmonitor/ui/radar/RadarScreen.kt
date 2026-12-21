package com.hcmus.bleenvmonitor.ui.radar

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.hcmus.bleenvmonitor.data.ble.GattState
import com.hcmus.bleenvmonitor.ui.theme.AmberModerate
import com.hcmus.bleenvmonitor.ui.theme.EmeraldAccent
import com.hcmus.bleenvmonitor.ui.theme.RedAlert
import com.hcmus.bleenvmonitor.ui.theme.SkyPressureAccent
import com.hcmus.bleenvmonitor.ui.theme.SlateSurface
import com.hcmus.bleenvmonitor.ui.theme.TextSecondary
import java.util.Locale

@Composable
fun RadarScreen(viewModel: RadarViewModel) {
    val devices by viewModel.radarDevices.collectAsState()
    val connectedMacs by viewModel.connectedMacs.collectAsState()
    val selectedMac by viewModel.selectedDeviceMac.collectAsState()
    val autoConnect by viewModel.autoConnectEnvBoards.collectAsState()
    val gattStatuses by viewModel.gattStatuses.collectAsState()
    val isAdv by viewModel.isAdvertising.collectAsState()
    val advError by viewModel.advError.collectAsState()

    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        // 1. Phone BLE Advertiser Card (Primary 0xFFFE + Scan Response Local Name)
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            Column(modifier = Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            text = "Phát quảng bá BLE từ Điện thoại",
                            style = MaterialTheme.typography.titleSmall,
                            fontWeight = FontWeight.Bold
                        )
                        Text(
                            text = if (isAdv) "ĐANG PHÁT SÓNG (Ch 37, 38, 39)" else "Đang tắt quảng bá",
                            color = if (isAdv) EmeraldAccent else TextSecondary,
                            style = MaterialTheme.typography.labelSmall
                        )
                    }
                    Switch(checked = isAdv, onCheckedChange = viewModel::togglePhoneAdvertising)
                }

                Text(
                    text = "Gói chính (0xFFFE): ID=${viewModel.phoneIdHex} • ScanRsp: ${viewModel.phoneName}",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary
                )
                if (advError != null) {
                    Text(advError!!, style = MaterialTheme.typography.bodySmall, color = RedAlert)
                }
            }
        }

        // 2. Auto-Connect Toggle (Default OFF to avoid cross-talk in crowded classrooms)
        Card(
            colors = CardDefaults.cardColors(containerColor = SlateSurface),
            modifier = Modifier.fillMaxWidth()
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = 14.dp, vertical = 10.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = "Tự động kết nối board cảm biến (0x02FF)",
                        style = MaterialTheme.typography.bodyMedium,
                        fontWeight = FontWeight.Medium
                    )
                    Text(
                        text = "Mặc định TẮT để tự chọn đúng board của nhóm",
                        style = MaterialTheme.typography.labelSmall,
                        color = TextSecondary
                    )
                }
                Switch(checked = autoConnect, onCheckedChange = viewModel::setAutoConnect)
            }
        }

        // 3. Surrounding BLE Devices List with Connect / Disconnect
        Text(
            text = "Thiết bị BLE xung quanh (${devices.size})",
            style = MaterialTheme.typography.titleMedium
        )

        if (devices.isEmpty()) {
            Card(
                colors = CardDefaults.cardColors(containerColor = SlateSurface),
                modifier = Modifier.fillMaxWidth()
            ) {
                Text(
                    text = "Chưa phát hiện thiết bị BLE nào. Hãy bật Bluetooth hoặc bật Sim Mode ở Tab Home.",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary,
                    modifier = Modifier.padding(16.dp)
                )
            }
        }

        LazyColumn(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(devices, key = { it.macAddress }) { dev ->
                val macKey = dev.macAddress.uppercase(Locale.US)
                val isEnvConnected = connectedMacs.contains(macKey)
                val isSelected = selectedMac != null && selectedMac.equals(macKey, ignoreCase = true)
                val gattStatus = gattStatuses[macKey]

                Card(
                    colors = CardDefaults.cardColors(containerColor = SlateSurface),
                    border = if (isEnvConnected || gattStatus?.state == GattState.CONNECTED) {
                        BorderStroke(1.5.dp, EmeraldAccent)
                    } else null,
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically
                        ) {
                            Text(
                                text = if (dev.isEnvBoard) "★ ${dev.name} (0x02FF)" else dev.name,
                                color = if (dev.isEnvBoard) EmeraldAccent else MaterialTheme.colorScheme.onSurface,
                                style = MaterialTheme.typography.titleSmall,
                                fontWeight = if (dev.isEnvBoard) FontWeight.Bold else FontWeight.Normal
                            )
                            Text(
                                text = "${dev.rssi} dBm",
                                color = SkyPressureAccent,
                                style = MaterialTheme.typography.labelMedium
                            )
                        }

                        Text(
                            text = if (dev.isEnvBoard) {
                                "MAC: ${dev.macAddress} • Data: ${dev.rawManufacturerHex}"
                            } else {
                                "MAC: ${dev.macAddress} • Thiết bị BLE thông thường"
                            },
                            style = MaterialTheme.typography.bodySmall,
                            color = TextSecondary
                        )

                        if (dev.isEnvBoard) {
                            if (isEnvConnected) {
                                Row(
                                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                                    modifier = Modifier.fillMaxWidth()
                                ) {
                                    OutlinedButton(
                                        onClick = { viewModel.selectForDashboard(dev.macAddress) },
                                        modifier = Modifier.weight(1f)
                                    ) {
                                        Text(if (isSelected) "Đang xem ✓" else "Xem Home")
                                    }
                                    OutlinedButton(
                                        onClick = { viewModel.disconnectEnvBoard(dev.macAddress) },
                                        colors = ButtonDefaults.outlinedButtonColors(contentColor = RedAlert),
                                        border = BorderStroke(1.dp, RedAlert),
                                        modifier = Modifier.weight(1f)
                                    ) {
                                        Text("Ngắt kết nối")
                                    }
                                }
                            } else {
                                Button(
                                    onClick = { viewModel.connectEnvBoard(dev.macAddress) },
                                    modifier = Modifier.fillMaxWidth()
                                ) {
                                    Text("Kết nối Board cảm biến")
                                }
                            }
                        } else {
                            // Standard surrounding BLE peripheral -> real GATT Connect / Disconnect
                            val state = gattStatus?.state ?: GattState.DISCONNECTED
                            if (gattStatus?.errorNote != null) {
                                Text(
                                    text = gattStatus.errorNote,
                                    style = MaterialTheme.typography.labelSmall,
                                    color = AmberModerate
                                )
                            }
                            when (state) {
                                GattState.DISCONNECTED -> {
                                    OutlinedButton(
                                        onClick = { viewModel.connectGatt(dev.macAddress) },
                                        modifier = Modifier.fillMaxWidth()
                                    ) {
                                        Text("Kết nối (BLE GATT)")
                                    }
                                }
                                GattState.CONNECTING -> {
                                    OutlinedButton(
                                        onClick = { viewModel.disconnectGatt(dev.macAddress) },
                                        modifier = Modifier.fillMaxWidth()
                                    ) {
                                        Text("Đang kết nối GATT... (Bấm để hủy)")
                                    }
                                }
                                GattState.CONNECTED -> {
                                    Row(
                                        horizontalArrangement = Arrangement.SpaceBetween,
                                        verticalAlignment = Alignment.CenterVertically,
                                        modifier = Modifier.fillMaxWidth()
                                    ) {
                                        Text(
                                            text = "● GATT Connected (${gattStatus?.serviceCount ?: 0} services)",
                                            color = EmeraldAccent,
                                            style = MaterialTheme.typography.labelMedium
                                        )
                                        OutlinedButton(
                                            onClick = { viewModel.disconnectGatt(dev.macAddress) },
                                            colors = ButtonDefaults.outlinedButtonColors(contentColor = RedAlert),
                                            border = BorderStroke(1.dp, RedAlert)
                                        ) {
                                            Text("Ngắt kết nối")
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
