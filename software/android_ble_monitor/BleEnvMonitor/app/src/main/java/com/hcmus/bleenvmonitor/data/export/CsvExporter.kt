package com.hcmus.bleenvmonitor.data.export

import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import androidx.core.content.FileProvider
import com.hcmus.bleenvmonitor.data.local.SensorEntity
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

object CsvExporter {

    private const val HEADER =
        "id,session_id,timestamp_epoch_ms,datetime_local,device_name,mac_address,rssi_dbm,aht_temp_c,aht_hum_pct,bmp_press_hpa,bmp_temp_c,altitude_m,dew_point_c"

    private fun formatCsvContent(records: List<SensorEntity>): String {
        val dtFmt = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US)
        return buildString {
            // UTF-8 BOM so Microsoft Excel opens Vietnamese/headers cleanly
            append('\uFEFF')
            appendLine(HEADER)
            for (r in records) {
                val dt = dtFmt.format(Date(r.timestamp))
                appendLine(
                    "${r.id},${escapeCsv(r.sessionId)},${r.timestamp},$dt,${escapeCsv(r.deviceName)},${r.macAddress}," +
                        "${r.rssi},${"%.2f".format(Locale.US, r.ahtTemp)},${"%.2f".format(Locale.US, r.ahtHum)}," +
                        "${"%.1f".format(Locale.US, r.bmpPress)},${"%.2f".format(Locale.US, r.bmpTemp)}," +
                        "${"%.1f".format(Locale.US, r.altitude)},${"%.2f".format(Locale.US, r.dewPoint)}"
                )
            }
        }
    }

    private fun escapeCsv(raw: String): String {
        if (raw.contains(',') || raw.contains('"') || raw.contains('\n')) {
            return "\"${raw.replace("\"", "\"\"")}\""
        }
        return raw
    }

    fun exportToDownloads(context: Context, records: List<SensorEntity>): Result<String> = runCatching {
        if (records.isEmpty()) error("Chưa có dữ liệu trong Room DB để xuất")
        val stamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val fileName = "env_data_$stamp.csv"
        val csvBytes = formatCsvContent(records).toByteArray(Charsets.UTF_8)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val values = ContentValues().apply {
                put(MediaStore.Downloads.DISPLAY_NAME, fileName)
                put(MediaStore.Downloads.MIME_TYPE, "text/csv")
                put(MediaStore.Downloads.RELATIVE_PATH, Environment.DIRECTORY_DOWNLOADS)
            }
            val uri = context.contentResolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)
                ?: error("Không thể tạo tệp trong thư mục Downloads")
            context.contentResolver.openOutputStream(uri)?.use { it.write(csvBytes) }
                ?: error("Không thể ghi dữ liệu vào tệp CSV")
        } else {
            val dir = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)
            dir.mkdirs()
            File(dir, fileName).writeBytes(csvBytes)
        }
        fileName
    }

    fun shareCsv(context: Context, records: List<SensorEntity>): Result<Intent> = runCatching {
        if (records.isEmpty()) error("Chưa có dữ liệu để chia sẻ")
        val stamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val exportDir = File(context.cacheDir, "exports").apply { mkdirs() }
        val file = File(exportDir, "env_data_$stamp.csv")
        file.writeText(formatCsvContent(records), Charsets.UTF_8)

        val uri = FileProvider.getUriForFile(
            context,
            "${context.packageName}.fileprovider",
            file
        )
        Intent(Intent.ACTION_SEND).apply {
            type = "text/csv"
            putExtra(Intent.EXTRA_STREAM, uri)
            putExtra(Intent.EXTRA_SUBJECT, "BLE Environment Monitor Data ($stamp)")
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        }
    }
}
