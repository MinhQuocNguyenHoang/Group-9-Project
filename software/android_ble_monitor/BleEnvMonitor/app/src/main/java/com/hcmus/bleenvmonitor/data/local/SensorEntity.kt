package com.hcmus.bleenvmonitor.data.local

import androidx.room.ColumnInfo
import androidx.room.Entity
import androidx.room.PrimaryKey

@Entity(tableName = "sensor_records")
data class SensorEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0L,
    @ColumnInfo(name = "session_id") val sessionId: String,
    @ColumnInfo(name = "timestamp") val timestamp: Long,
    @ColumnInfo(name = "device_name") val deviceName: String,
    @ColumnInfo(name = "mac_address") val macAddress: String,
    @ColumnInfo(name = "rssi") val rssi: Int,
    @ColumnInfo(name = "aht_temp") val ahtTemp: Float,
    @ColumnInfo(name = "aht_hum") val ahtHum: Float,
    @ColumnInfo(name = "bmp_press") val bmpPress: Float,
    @ColumnInfo(name = "bmp_temp") val bmpTemp: Float,
    @ColumnInfo(name = "altitude") val altitude: Float,
    @ColumnInfo(name = "dew_point") val dewPoint: Float
)
