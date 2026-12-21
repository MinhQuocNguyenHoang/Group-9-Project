package com.hcmus.bleenvmonitor.ui.analytics

import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import com.hcmus.bleenvmonitor.data.repository.EnvRepository
import com.hcmus.bleenvmonitor.domain.model.ActiveDeviceState
import com.hcmus.bleenvmonitor.domain.model.SensorPacket
import com.hcmus.bleenvmonitor.domain.model.SessionAnalytics
import kotlinx.coroutines.flow.StateFlow

class AnalyticsViewModel(private val repo: EnvRepository) : ViewModel() {
    val connectedDevices: StateFlow<List<ActiveDeviceState>> = repo.connectedDevices
    val selectedDeviceMac: StateFlow<String?> = repo.selectedDeviceMac
    val liveSamples: StateFlow<List<SensorPacket>> = repo.liveChartSamples
    val analytics: StateFlow<SessionAnalytics> = repo.sessionAnalytics
    val highTempThresholdC: StateFlow<Float> = repo.highTempThresholdC
    val sessionId: StateFlow<String> = repo.currentSessionId

    fun selectDevice(macAddress: String) = repo.selectDevice(macAddress)

    fun startNewSession() = repo.startNewSession()

    class Factory(private val repo: EnvRepository) : ViewModelProvider.Factory {
        @Suppress("UNCHECKED_CAST")
        override fun <T : ViewModel> create(modelClass: Class<T>): T = AnalyticsViewModel(repo) as T
    }
}
