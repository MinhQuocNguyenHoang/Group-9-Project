package com.hcmus.bleenvmonitor.data.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.Locale
import java.util.concurrent.ConcurrentHashMap

enum class GattState {
    DISCONNECTED,
    CONNECTING,
    CONNECTED
}

data class GattDeviceStatus(
    val state: GattState = GattState.DISCONNECTED,
    val serviceCount: Int = 0,
    val errorNote: String? = null
)

/**
 * Lightweight GATT Client manager for standard surrounding BLE peripherals (non-0x02FF).
 * Properly closes BluetoothGatt handles on disconnect/error to avoid Android's 7-client leak.
 */
class BleGattManager(private val context: Context) {

    private val bluetoothManager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
    private val activeGatts = ConcurrentHashMap<String, BluetoothGatt>()

    private val _gattStatuses = MutableStateFlow<Map<String, GattDeviceStatus>>(emptyMap())
    val gattStatuses: StateFlow<Map<String, GattDeviceStatus>> = _gattStatuses.asStateFlow()

    @SuppressLint("MissingPermission")
    fun connect(macAddress: String) {
        val key = macAddress.uppercase(Locale.US)
        if (activeGatts.containsKey(key)) return

        val adapter = bluetoothManager.adapter ?: return
        val device = runCatching { adapter.getRemoteDevice(key) }.getOrNull() ?: return

        updateStatus(key, GattDeviceStatus(state = GattState.CONNECTING))

        val callback = object : BluetoothGattCallback() {
            override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    closeGatt(key, gatt, errorNote = "GATT lỗi (status=$status)")
                    return
                }
                when (newState) {
                    BluetoothProfile.STATE_CONNECTED -> {
                        updateStatus(key, GattDeviceStatus(state = GattState.CONNECTED))
                        runCatching { gatt.discoverServices() }
                    }
                    BluetoothProfile.STATE_DISCONNECTED -> {
                        closeGatt(key, gatt, errorNote = null)
                    }
                }
            }

            override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
                if (status == BluetoothGatt.GATT_SUCCESS) {
                    updateStatus(
                        key,
                        GattDeviceStatus(
                            state = GattState.CONNECTED,
                            serviceCount = gatt.services.size
                        )
                    )
                }
            }
        }

        val gatt = runCatching {
            device.connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE)
        }.getOrNull()

        if (gatt != null) {
            activeGatts[key] = gatt
        } else {
            updateStatus(key, GattDeviceStatus(state = GattState.DISCONNECTED, errorNote = "Không thể mở kết nối GATT"))
        }
    }

    @SuppressLint("MissingPermission")
    fun disconnect(macAddress: String) {
        val key = macAddress.uppercase(Locale.US)
        val gatt = activeGatts.remove(key)
        if (gatt != null) {
            runCatching { gatt.disconnect() }
            runCatching { gatt.close() }
        }
        removeStatus(key)
    }

    @SuppressLint("MissingPermission")
    private fun closeGatt(key: String, gatt: BluetoothGatt, errorNote: String?) {
        activeGatts.remove(key)
        runCatching { gatt.close() }
        if (errorNote != null) {
            updateStatus(key, GattDeviceStatus(state = GattState.DISCONNECTED, errorNote = errorNote))
        } else {
            removeStatus(key)
        }
    }

    private fun updateStatus(key: String, status: GattDeviceStatus) {
        val next = LinkedHashMap(_gattStatuses.value)
        next[key] = status
        _gattStatuses.value = next
    }

    private fun removeStatus(key: String) {
        val next = LinkedHashMap(_gattStatuses.value)
        next.remove(key)
        _gattStatuses.value = next
    }
}
