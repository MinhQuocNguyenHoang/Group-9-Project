package com.hcmus.bleenvmonitor.ui.radar

import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import com.hcmus.bleenvmonitor.data.ble.GattDeviceStatus
import com.hcmus.bleenvmonitor.data.repository.EnvRepository
import com.hcmus.bleenvmonitor.domain.model.RadarDevice
import kotlinx.coroutines.flow.StateFlow

class RadarViewModel(private val repo: EnvRepository) : ViewModel() {
    val radarDevices: StateFlow<List<RadarDevice>> = repo.radarDevices
    val connectedMacs: StateFlow<Set<String>> = repo.connectedMacs
    val selectedDeviceMac: StateFlow<String?> = repo.selectedDeviceMac
    val autoConnectEnvBoards: StateFlow<Boolean> = repo.autoConnectEnvBoards
    val gattStatuses: StateFlow<Map<String, GattDeviceStatus>> = repo.gattStatuses
    val isAdvertising: StateFlow<Boolean> = repo.advertiser.isAdvertising
    val advError: StateFlow<String?> = repo.advertiser.errorMessage
    val phoneIdHex: String = repo.advertiser.phoneIdHex
    val phoneName: String get() = repo.advertiser.getLocalBluetoothName()

    fun togglePhoneAdvertising(enable: Boolean) {
        if (enable) repo.advertiser.startAdvertising() else repo.advertiser.stopAdvertising()
    }

    fun setAutoConnect(enable: Boolean) = repo.setAutoConnectEnvBoards(enable)

    fun connectEnvBoard(macAddress: String) = repo.connectEnvBoard(macAddress)

    fun disconnectEnvBoard(macAddress: String) = repo.disconnectEnvBoard(macAddress)

    fun selectForDashboard(macAddress: String) = repo.selectDevice(macAddress)

    fun connectGatt(macAddress: String) = repo.connectGattDevice(macAddress)

    fun disconnectGatt(macAddress: String) = repo.disconnectGattDevice(macAddress)

    class Factory(private val repo: EnvRepository) : ViewModelProvider.Factory {
        @Suppress("UNCHECKED_CAST")
        override fun <T : ViewModel> create(modelClass: Class<T>): T = RadarViewModel(repo) as T
    }
}
