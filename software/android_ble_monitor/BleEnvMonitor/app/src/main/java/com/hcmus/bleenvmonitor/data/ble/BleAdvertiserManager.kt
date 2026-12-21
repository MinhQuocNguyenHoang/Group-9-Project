package com.hcmus.bleenvmonitor.data.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.le.AdvertiseCallback
import android.bluetooth.le.AdvertiseData
import android.bluetooth.le.AdvertiseSettings
import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.nio.ByteBuffer
import kotlin.random.Random

/**
 * Broadcasts phone identity using a 2-packet pattern:
 *  - Primary Advertising Data: Company ID 0xFFFE + 4-byte Phone_ID + 1-byte App Status (10B total)
 *  - Scan Response Data: Phone Local Name (prevents ADVERTISE_FAILED_DATA_TOO_LARGE on long device names)
 */
class BleAdvertiserManager(context: Context) {

    companion object {
        const val PHONE_COMPANY_ID: Int = 0xFFFE
        const val APP_STATUS_ACTIVE: Byte = 0x01
    }

    private val bluetoothManager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager

    val phoneIdBytes: ByteArray = Random.nextBytes(4)
    val phoneIdHex: String = phoneIdBytes.joinToString("") { "%02X".format(it) }

    private val _isAdvertising = MutableStateFlow(false)
    val isAdvertising: StateFlow<Boolean> = _isAdvertising.asStateFlow()

    private val _errorMessage = MutableStateFlow<String?>(null)
    val errorMessage: StateFlow<String?> = _errorMessage.asStateFlow()

    private val advertiseCallback = object : AdvertiseCallback() {
        override fun onStartSuccess(settingsInEffect: AdvertiseSettings) {
            _isAdvertising.value = true
            _errorMessage.value = null
        }

        override fun onStartFailure(errorCode: Int) {
            _isAdvertising.value = false
            _errorMessage.value = "BLE Advertise failed (code=$errorCode)"
        }
    }

    @SuppressLint("MissingPermission")
    fun getLocalBluetoothName(): String = bluetoothManager.adapter?.name ?: "Android_Phone"

    @SuppressLint("MissingPermission")
    fun startAdvertising() {
        val advertiser = bluetoothManager.adapter?.bluetoothLeAdvertiser
        if (advertiser == null) {
            _errorMessage.value = "Thiết bị không hỗ trợ BLE Advertising"
            return
        }

        val payload = ByteBuffer.allocate(5)
            .put(phoneIdBytes)
            .put(APP_STATUS_ACTIVE)
            .array()

        val settings = AdvertiseSettings.Builder()
            .setAdvertiseMode(AdvertiseSettings.ADVERTISE_MODE_BALANCED)
            .setTxPowerLevel(AdvertiseSettings.ADVERTISE_TX_POWER_MEDIUM)
            .setConnectable(false)
            .build()

        val primaryData = AdvertiseData.Builder()
            .setIncludeDeviceName(false)
            .addManufacturerData(PHONE_COMPANY_ID, payload)
            .build()

        val scanResponse = AdvertiseData.Builder()
            .setIncludeDeviceName(true)
            .build()

        advertiser.startAdvertising(settings, primaryData, scanResponse, advertiseCallback)
    }

    @SuppressLint("MissingPermission")
    fun stopAdvertising() {
        bluetoothManager.adapter?.bluetoothLeAdvertiser?.stopAdvertising(advertiseCallback)
        _isAdvertising.value = false
    }
}
