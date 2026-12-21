package com.hcmus.bleenvmonitor

import android.app.Application
import com.hcmus.bleenvmonitor.data.alert.AlertController
import com.hcmus.bleenvmonitor.data.ble.BleAdvertiserManager
import com.hcmus.bleenvmonitor.data.ble.BleGattManager
import com.hcmus.bleenvmonitor.data.ble.BlePacketSimulator
import com.hcmus.bleenvmonitor.data.ble.BleScannerManager
import com.hcmus.bleenvmonitor.data.local.AppDatabase
import com.hcmus.bleenvmonitor.data.repository.EnvRepository
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob

class BleEnvApp : Application() {

    private val appScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)

    lateinit var database: AppDatabase
        private set

    lateinit var repository: EnvRepository
        private set

    override fun onCreate() {
        super.onCreate()
        database = AppDatabase.build(this)
        val scanner = BleScannerManager(this, appScope)
        val advertiser = BleAdvertiserManager(this)
        val gattManager = BleGattManager(this)
        val simulator = BlePacketSimulator(appScope)
        val alertController = AlertController(this)
        repository = EnvRepository(
            scanner = scanner,
            advertiser = advertiser,
            gattManager = gattManager,
            simulator = simulator,
            alertController = alertController,
            dao = database.sensorDao(),
            scope = appScope
        )
    }
}
