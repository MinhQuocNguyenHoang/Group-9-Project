package com.hcmus.bleenvmonitor.data.repository

import android.content.Context
import android.content.Intent
import androidx.core.content.ContextCompat
import com.hcmus.bleenvmonitor.data.alert.AlertController
import com.hcmus.bleenvmonitor.data.ble.BleAdvertiserManager
import com.hcmus.bleenvmonitor.data.ble.BleGattManager
import com.hcmus.bleenvmonitor.data.ble.BlePacketSimulator
import com.hcmus.bleenvmonitor.data.ble.BleScannerManager
import com.hcmus.bleenvmonitor.data.ble.GattDeviceStatus
import com.hcmus.bleenvmonitor.data.local.SensorDao
import com.hcmus.bleenvmonitor.data.local.SensorEntity
import com.hcmus.bleenvmonitor.domain.analyzer.EnvAnalyzer
import com.hcmus.bleenvmonitor.domain.model.ActiveDeviceState
import com.hcmus.bleenvmonitor.domain.model.ConnectionStatus
import com.hcmus.bleenvmonitor.domain.model.RadarDevice
import com.hcmus.bleenvmonitor.domain.model.SensorPacket
import com.hcmus.bleenvmonitor.domain.model.SessionAnalytics
import com.hcmus.bleenvmonitor.service.BleMonitorService
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.merge
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Blinker-style Multi-Device Repository (Câu 1 + Điểm cộng 1):
 *  - Explicit Connect / Disconnect allow-list (connectedMacs) for EFR32 0x02FF sensor boards
 *    (autoConnectEnvBoards defaults to FALSE to prevent cross-talk from neighboring groups)
 *  - Real BLE GATT Connect / Disconnect via BleGattManager for surrounding non-0x02FF devices
 *  - Independent 60-sample rolling chart window + Online/Offline heartbeat + Room SQLite logging per device
 */
class EnvRepository(
    private val scanner: BleScannerManager,
    val advertiser: BleAdvertiserManager,
    private val gattManager: BleGattManager,
    val simulator: BlePacketSimulator,
    private val alertController: AlertController,
    private val dao: SensorDao,
    private val scope: CoroutineScope
) {
    companion object {
        private const val HEARTBEAT_TIMEOUT_MS = 5_000L
        private const val CHART_WINDOW_SIZE = 60
        private const val MIN_DB_INSERT_INTERVAL_MS = 1_000L
    }

    private data class DeviceSessionEntry(
        var activeState: ActiveDeviceState,
        val samples: ArrayDeque<SensorPacket> = ArrayDeque(),
        var lastDbInsertMs: Long = 0L
    )

    private val deviceMapLock = Any()
    private val deviceSessions = LinkedHashMap<String, DeviceSessionEntry>()
    private val latestSeenPackets = LinkedHashMap<String, SensorPacket>()

    // --- Explicit Connect / Disconnect State (Default: Auto-Connect OFF) ---
    private val _autoConnectEnvBoards = MutableStateFlow(false)
    val autoConnectEnvBoards: StateFlow<Boolean> = _autoConnectEnvBoards.asStateFlow()

    private val _connectedMacs = MutableStateFlow<Set<String>>(emptySet())
    val connectedMacs: StateFlow<Set<String>> = _connectedMacs.asStateFlow()

    val gattStatuses: StateFlow<Map<String, GattDeviceStatus>> = gattManager.gattStatuses

    // --- Multi-Device Blinker State ---
    private val _currentSessionId = MutableStateFlow(generateSessionId())
    val currentSessionId: StateFlow<String> = _currentSessionId.asStateFlow()

    private val _connectedDevices = MutableStateFlow<List<ActiveDeviceState>>(emptyList())
    val connectedDevices: StateFlow<List<ActiveDeviceState>> = _connectedDevices.asStateFlow()

    private val _selectedDeviceMac = MutableStateFlow<String?>(null)
    val selectedDeviceMac: StateFlow<String?> = _selectedDeviceMac.asStateFlow()

    private val _activeDevice = MutableStateFlow(ActiveDeviceState())
    val activeDevice: StateFlow<ActiveDeviceState> = _activeDevice.asStateFlow()

    private val _liveChartSamples = MutableStateFlow<List<SensorPacket>>(emptyList())
    val liveChartSamples: StateFlow<List<SensorPacket>> = _liveChartSamples.asStateFlow()

    private val _sessionAnalytics = MutableStateFlow(SessionAnalytics())
    val sessionAnalytics: StateFlow<SessionAnalytics> = _sessionAnalytics.asStateFlow()

    private val _highTempThresholdC = MutableStateFlow(35.0f)
    val highTempThresholdC: StateFlow<Float> = _highTempThresholdC.asStateFlow()

    private val _alertEnabled = MutableStateFlow(true)
    val alertEnabled: StateFlow<Boolean> = _alertEnabled.asStateFlow()

    private val _isBackgroundRunning = MutableStateFlow(false)
    val isBackgroundRunning: StateFlow<Boolean> = _isBackgroundRunning.asStateFlow()

    val isScanning: StateFlow<Boolean> = scanner.isScanning
    val scanStatusMessage: StateFlow<String?> = scanner.scanStatusMessage
    val recentRecords: Flow<List<SensorEntity>> = dao.observeRecent(300)

    val radarDevices: StateFlow<List<RadarDevice>> = combine(
        scanner.radarDevices,
        simulator.simRadarDevices
    ) { realList, simList ->
        val merged = LinkedHashMap<String, RadarDevice>()
        simList.forEach { merged[it.macAddress] = it }
        realList.forEach { merged[it.macAddress] = it }
        merged.values.sortedWith(
            compareByDescending<RadarDevice> { it.isEnvBoard }
                .thenByDescending { it.rssi }
        )
    }.stateIn(scope, SharingStarted.Eagerly, emptyList())

    init {
        startIngestion()
        startHeartbeatWatchdog()
    }

    private fun startIngestion() {
        scope.launch {
            merge(scanner.sensorPackets, simulator.packets).collect { packet ->
                val shouldInsertDb = updateDeviceSession(packet)
                if (shouldInsertDb) {
                    dao.insert(packet.toEntity(_currentSessionId.value))
                }
            }
        }
    }

    private fun updateDeviceSession(packet: SensorPacket): Boolean {
        val macKey = packet.macAddress.uppercase(Locale.US)
        val threshold = _highTempThresholdC.value
        var shouldInsert = false
        var isCurrentlySelected = false

        synchronized(deviceMapLock) {
            latestSeenPackets[macKey] = packet

            val isAllowed = _connectedMacs.value.contains(macKey)
            if (!isAllowed) {
                if (_autoConnectEnvBoards.value) {
                    _connectedMacs.value = _connectedMacs.value + macKey
                } else {
                    return false
                }
            }

            val entry = deviceSessions.getOrPut(macKey) {
                DeviceSessionEntry(
                    activeState = ActiveDeviceState(
                        status = ConnectionStatus.ONLINE,
                        latestPacket = packet,
                        lastSeenMs = packet.timestampMs
                    )
                )
            }

            entry.activeState = ActiveDeviceState(
                status = ConnectionStatus.ONLINE,
                latestPacket = packet,
                lastSeenMs = packet.timestampMs
            )
            if (entry.samples.size >= CHART_WINDOW_SIZE) {
                entry.samples.removeFirst()
            }
            entry.samples.addLast(packet)

            if (packet.timestampMs - entry.lastDbInsertMs >= MIN_DB_INSERT_INTERVAL_MS) {
                entry.lastDbInsertMs = packet.timestampMs
                shouldInsert = true
            }

            if (_selectedDeviceMac.value == null) {
                _selectedDeviceMac.value = macKey
            }
            isCurrentlySelected = _selectedDeviceMac.value.equals(macKey, ignoreCase = true)

            publishDeviceStatesLocked(threshold)
        }

        if (isCurrentlySelected) {
            alertController.checkAndTrigger(
                tempC = packet.ahtTempC,
                thresholdC = threshold,
                enabled = _alertEnabled.value,
                nowMs = packet.timestampMs
            )
        }

        return shouldInsert
    }

    private fun publishDeviceStatesLocked(thresholdC: Float) {
        val sortedList = deviceSessions.values
            .map { it.activeState }
            .sortedWith(
                compareByDescending<ActiveDeviceState> { it.status == ConnectionStatus.ONLINE }
                    .thenByDescending { it.latestPacket?.rssi ?: -120 }
            )
        _connectedDevices.value = sortedList

        val selKey = _selectedDeviceMac.value?.uppercase(Locale.US)
        val selectedEntry = selKey?.let { deviceSessions[it] }
        if (selectedEntry != null) {
            val sampleSnapshot = selectedEntry.samples.toList()
            _activeDevice.value = selectedEntry.activeState
            _liveChartSamples.value = sampleSnapshot
            _sessionAnalytics.value = EnvAnalyzer.analyze(sampleSnapshot, thresholdC)
        } else {
            _activeDevice.value = ActiveDeviceState()
            _liveChartSamples.value = emptyList()
            _sessionAnalytics.value = SessionAnalytics()
        }
    }

    private fun startHeartbeatWatchdog() {
        scope.launch {
            while (isActive) {
                delay(1_000L)
                val now = System.currentTimeMillis()
                val threshold = _highTempThresholdC.value

                synchronized(deviceMapLock) {
                    var changed = false
                    for (entry in deviceSessions.values) {
                        if (entry.activeState.status == ConnectionStatus.ONLINE &&
                            now - entry.activeState.lastSeenMs > HEARTBEAT_TIMEOUT_MS
                        ) {
                            entry.activeState = entry.activeState.copy(status = ConnectionStatus.OFFLINE)
                            changed = true
                        }
                    }
                    if (changed) {
                        publishDeviceStatesLocked(threshold)
                    }
                }
            }
        }
    }

    // --- Explicit Connect / Disconnect Controls ---
    fun setAutoConnectEnvBoards(enable: Boolean) {
        _autoConnectEnvBoards.value = enable
    }

    fun connectEnvBoard(macAddress: String) {
        val macKey = macAddress.uppercase(Locale.US)
        synchronized(deviceMapLock) {
            _connectedMacs.value = _connectedMacs.value + macKey
            val latest = latestSeenPackets[macKey]
            if (latest != null && !deviceSessions.containsKey(macKey)) {
                val entry = DeviceSessionEntry(
                    activeState = ActiveDeviceState(
                        status = ConnectionStatus.ONLINE,
                        latestPacket = latest,
                        lastSeenMs = latest.timestampMs
                    )
                )
                entry.samples.addLast(latest)
                deviceSessions[macKey] = entry
            }
            _selectedDeviceMac.value = macKey
            publishDeviceStatesLocked(_highTempThresholdC.value)
        }
    }

    fun disconnectEnvBoard(macAddress: String) {
        val macKey = macAddress.uppercase(Locale.US)
        synchronized(deviceMapLock) {
            _connectedMacs.value = _connectedMacs.value - macKey
            deviceSessions.remove(macKey)
            if (_selectedDeviceMac.value.equals(macKey, ignoreCase = true)) {
                _selectedDeviceMac.value = deviceSessions.keys.firstOrNull()
            }
            publishDeviceStatesLocked(_highTempThresholdC.value)
        }
    }

    fun connectGattDevice(macAddress: String) = gattManager.connect(macAddress)

    fun disconnectGattDevice(macAddress: String) = gattManager.disconnect(macAddress)

    fun setSimulatorRunning(enable: Boolean) {
        simulator.setRunning(enable)
        if (enable) {
            synchronized(deviceMapLock) {
                _connectedMacs.value = _connectedMacs.value + setOf(
                    BlePacketSimulator.SIM_PRIMARY_MAC,
                    BlePacketSimulator.SIM_BOARD2_MAC,
                    BlePacketSimulator.SIM_BOARD3_MAC
                )
            }
        } else {
            disconnectEnvBoard(BlePacketSimulator.SIM_PRIMARY_MAC)
            disconnectEnvBoard(BlePacketSimulator.SIM_BOARD2_MAC)
            disconnectEnvBoard(BlePacketSimulator.SIM_BOARD3_MAC)
        }
    }

    // --- Multi-Device Selection Controls ---
    fun selectDevice(macAddress: String) {
        val macKey = macAddress.uppercase(Locale.US)
        synchronized(deviceMapLock) {
            _selectedDeviceMac.value = macKey
            publishDeviceStatesLocked(_highTempThresholdC.value)
        }
    }

    fun removeOfflineDevices() {
        synchronized(deviceMapLock) {
            val offlineKeys = deviceSessions
                .filterValues { it.activeState.status == ConnectionStatus.OFFLINE }
                .keys
                .toSet()
            offlineKeys.forEach { deviceSessions.remove(it) }
            _connectedMacs.value = _connectedMacs.value - offlineKeys
            val currentSel = _selectedDeviceMac.value
            if (currentSel != null && !deviceSessions.containsKey(currentSel.uppercase(Locale.US))) {
                _selectedDeviceMac.value = deviceSessions.keys.firstOrNull()
            }
            publishDeviceStatesLocked(_highTempThresholdC.value)
        }
    }

    // --- Sensor & Service Controls ---
    fun setHighTempThreshold(thresholdC: Float) {
        val clamped = thresholdC.coerceIn(25.0f, 50.0f)
        _highTempThresholdC.value = clamped
        synchronized(deviceMapLock) {
            publishDeviceStatesLocked(clamped)
        }
    }

    fun setAlertEnabled(enabled: Boolean) {
        _alertEnabled.value = enabled
    }

    fun startNewSession() {
        _currentSessionId.value = generateSessionId()
        synchronized(deviceMapLock) {
            deviceSessions.values.forEach { it.samples.clear() }
            publishDeviceStatesLocked(_highTempThresholdC.value)
        }
    }

    fun setBackgroundMonitoring(context: Context, enable: Boolean) {
        val intent = Intent(context, BleMonitorService::class.java).apply {
            action = if (enable) BleMonitorService.ACTION_START else BleMonitorService.ACTION_STOP
        }
        if (enable) {
            ContextCompat.startForegroundService(context, intent)
        } else {
            context.startService(intent)
        }
        _isBackgroundRunning.value = enable
    }

    fun isBluetoothEnabled(): Boolean = scanner.isBluetoothEnabled()
    fun startBleScan() = scanner.startScanning()
    fun stopBleScan() = scanner.stopScanning()
    suspend fun getAllRecordsForExport(): List<SensorEntity> = dao.getAllForExport()
    suspend fun clearHistory() = dao.clearAll()

    private fun generateSessionId(): String =
        "SES_" + SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())

    private fun SensorPacket.toEntity(sessionId: String) = SensorEntity(
        sessionId = sessionId,
        timestamp = timestampMs,
        deviceName = deviceName,
        macAddress = macAddress,
        rssi = rssi,
        ahtTemp = ahtTempC,
        ahtHum = ahtHumPct,
        bmpPress = bmpPressHpa,
        bmpTemp = bmpTempC,
        altitude = altitudeM,
        dewPoint = dewPointC
    )
}
