package com.hcmus.bleenvmonitor.ui.history

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.hcmus.bleenvmonitor.ui.theme.EmeraldAccent
import com.hcmus.bleenvmonitor.ui.theme.SkyPressureAccent
import com.hcmus.bleenvmonitor.ui.theme.SlateSurface
import com.hcmus.bleenvmonitor.ui.theme.TextSecondary
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

@Composable
fun HistoryScreen(viewModel: HistoryViewModel) {
    val context = LocalContext.current
    val records by viewModel.filteredRecords.collectAsState()
    val query by viewModel.searchQuery.collectAsState()
    val status by viewModel.exportStatus.collectAsState()
    val timeFormatter = remember { SimpleDateFormat("HH:mm:ss dd/MM", Locale.US) }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        // Action Buttons: Save to Downloads, Share (Zalo/Drive), Clear DB
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
            Button(
                onClick = { viewModel.exportCsv(context) },
                modifier = Modifier.weight(1.1f)
            ) {
                Text("Lưu CSV")
            }
            OutlinedButton(
                onClick = { viewModel.shareCsv(context) },
                modifier = Modifier.weight(1.1f)
            ) {
                Text("Gửi CSV")
            }
            OutlinedButton(
                onClick = viewModel::clearAll,
                modifier = Modifier.weight(0.8f)
            ) {
                Text("Xóa")
            }
        }

        if (status != null) {
            Text(status!!, color = EmeraldAccent, style = MaterialTheme.typography.bodySmall)
        }

        OutlinedTextField(
            value = query,
            onValueChange = viewModel::setSearchQuery,
            label = { Text("Lọc theo tên thiết bị / mã phiên / MAC") },
            singleLine = true,
            modifier = Modifier.fillMaxWidth()
        )

        Text(
            text = "Room SQLite (${records.size} bản ghi hiển thị)",
            style = MaterialTheme.typography.titleSmall
        )

        LazyColumn(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            items(records, key = { it.id }) { r ->
                Card(
                    colors = CardDefaults.cardColors(containerColor = SlateSurface),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween
                        ) {
                            Text(
                                text = "#${r.id} • ${r.deviceName}",
                                style = MaterialTheme.typography.labelLarge,
                                fontWeight = FontWeight.Bold,
                                color = EmeraldAccent
                            )
                            Text(
                                text = timeFormatter.format(Date(r.timestamp)),
                                style = MaterialTheme.typography.labelSmall,
                                color = TextSecondary
                            )
                        }
                        Text(
                            text = "AHT20: %.2f°C | %.1f%%RH  •  BMP280: %.1f hPa | %.2f°C".format(
                                r.ahtTemp, r.ahtHum, r.bmpPress, r.bmpTemp
                            ),
                            style = MaterialTheme.typography.bodySmall
                        )
                        Text(
                            text = "${r.sessionId} • ${r.macAddress} (${r.rssi} dBm) • Alt %.1fm • Dew %.1f°C".format(
                                r.altitude, r.dewPoint
                            ),
                            style = MaterialTheme.typography.labelSmall,
                            color = SkyPressureAccent
                        )
                    }
                }
            }
        }
    }
}
