package com.hcmus.bleenvmonitor.ui.dashboard

import android.content.Context
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import com.hcmus.bleenvmonitor.data.repository.EnvRepository
import com.hcmus.bleenvmonitor.domain.model.ActiveDeviceState
import kotlinx.coroutines.flow.StateFlow

class DashboardViewModel(private val repo: EnvRepository) : ViewModel() {
    val connectedDevices: StateFlow<List<ActiveDeviceState>> = repo.connectedDevices
    val selectedDeviceMac: StateFlow<String?> = repo.selectedDeviceMac
    val activeDevice: StateFlow<ActiveDeviceState> = repo.activeDevice
    val isScanning: StateFlow<Boolean> = repo.isScanning
    val scanStatusMessage: StateFlow<String?> = repo.scanStatusMessage
    val highTempThresholdC: StateFlow<Float> = repo.highTempThresholdC
    val alertEnabled: StateFlow<Boolean> = repo.alertEnabled
    val isBackgroundRunning: StateFlow<Boolean> = repo.isBackgroundRunning
    val isSimRunning: StateFlow<Boolean> = repo.simulator.isRunning
    val isSimSpike: StateFlow<Boolean> = repo.simulator.spikeHighTemp

    fun isBluetoothEnabled(): Boolean = repo.isBluetoothEnabled()

    fun toggleScan(enable: Boolean) {
        if (enable) repo.startBleScan() else repo.stopBleScan()
    }

    fun selectDevice(macAddress: String) = repo.selectDevice(macAddress)

    fun disconnectDevice(macAddress: String) = repo.disconnectEnvBoard(macAddress)

    fun removeOfflineDevices() = repo.removeOfflineDevices()

    fun setThreshold(value: Float) = repo.setHighTempThreshold(value)

    fun setAlertEnabled(enable: Boolean) = repo.setAlertEnabled(enable)

    fun toggleBackgroundService(context: Context, enable: Boolean) =
        repo.setBackgroundMonitoring(context, enable)

    fun toggleSimulator(enable: Boolean) = repo.setSimulatorRunning(enable)

    fun toggleSimSpike(enable: Boolean) = repo.simulator.setSpikeHighTemp(enable)

    class Factory(private val repo: EnvRepository) : ViewModelProvider.Factory {
        @Suppress("UNCHECKED_CAST")
        override fun <T : ViewModel> create(modelClass: Class<T>): T = DashboardViewModel(repo) as T
    }
}
