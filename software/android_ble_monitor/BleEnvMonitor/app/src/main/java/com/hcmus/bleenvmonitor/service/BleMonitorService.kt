package com.hcmus.bleenvmonitor.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import com.hcmus.bleenvmonitor.BleEnvApp

/**
 * Foreground Service (connectedDevice) to keep BLE scanning & Room DB logging alive
 * even when the screen turns off or the user switches apps during demo/measurement.
 */
class BleMonitorService : Service() {

    companion object {
        const val CHANNEL_ID = "ble_env_monitor_channel"
        const val NOTIFICATION_ID = 1001
        const val ACTION_START = "com.hcmus.bleenvmonitor.START"
        const val ACTION_STOP = "com.hcmus.bleenvmonitor.STOP"
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val repo = (application as BleEnvApp).repository
        when (intent?.action) {
            ACTION_STOP -> {
                repo.stopBleScan()
                stopForeground(STOP_FOREGROUND_REMOVE)
                stopSelf()
            }
            else -> {
                val notification = buildNotification()
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                    startForeground(
                        NOTIFICATION_ID,
                        notification,
                        ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
                    )
                } else {
                    startForeground(NOTIFICATION_ID, notification)
                }
                repo.startBleScan()
            }
        }
        return START_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    private fun buildNotification(): Notification {
        val manager = getSystemService(NotificationManager::class.java)
        val channel = NotificationChannel(
            CHANNEL_ID,
            "BLE Environment Monitor",
            NotificationManager.IMPORTANCE_LOW
        )
        manager.createNotificationChannel(channel)

        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setContentTitle("BLE Environment Monitor")
            .setContentText("Đang quét và lưu dữ liệu cảm biến EFR32xG21...")
            .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
            .setOngoing(true)
            .build()
    }
}
