package com.hcmus.bleenvmonitor.data.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.location.LocationManager
import android.os.Build
import androidx.core.location.LocationManagerCompat
import com.hcmus.bleenvmonitor.domain.model.RadarDevice
import com.hcmus.bleenvmonitor.domain.model.SensorPacket
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Manages BluetoothLeScanner using a safe 4-minute scan / 5-second rest cycle
 * with explicit Location/GPS enabled check and clean error exit (no 4-min hang).
 */
class BleScannerManager(
    private val context: Context,
    private val scope: CoroutineScope
) {
    companion object {
        private const val SCAN_WINDOW_MS = 4 * 60 * 1000L
        private const val REST_WINDOW_MS = 5 * 1000L
        private const val STALE_DEVICE_MS = 30 * 1000L
    }

    private val bluetoothManager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
    private val locationManager = context.getSystemService(Context.LOCATION_SERVICE) as LocationManager

    private val _isScanning = MutableStateFlow(false)
    val isScanning: StateFlow<Boolean> = _isScanning.asStateFlow()

    private val _scanStatusMessage = MutableStateFlow<String?>(null)
    val scanStatusMessage: StateFlow<String?> = _scanStatusMessage.asStateFlow()

    private val _sensorPackets = MutableSharedFlow<SensorPacket>(extraBufferCapacity = 64)
    val sensorPackets: SharedFlow<SensorPacket> = _sensorPackets.asSharedFlow()

    private val _radarDevices = MutableStateFlow<List<RadarDevice>>(emptyList())
    val radarDevices: StateFlow<List<RadarDevice>> = _radarDevices.asStateFlow()

    private val radarMap = LinkedHashMap<String, RadarDevice>()
    private var scanCycleJob: Job? = null
    private var pruneJob: Job? = null

    fun isBluetoothEnabled(): Boolean = bluetoothManager.adapter?.isEnabled == true

    fun isLocationEnabled(): Boolean = LocationManagerCompat.isLocationEnabled(locationManager)

    private val scanCallback = object : ScanCallback() {
        @SuppressLint("MissingPermission")
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            handleResult(result)
        }

        override fun onBatchScanResults(results: MutableList<ScanResult>) {
            results.forEach { handleResult(it) }
        }

        override fun onScanFailed(errorCode: Int) {
            _isScanning.value = false
            _scanStatusMessage.value = "BLE Scan lỗi (mã=$errorCode)"
            scanCycleJob?.cancel()
            scanCycleJob = null
        }
    }

    @SuppressLint("MissingPermission")
    private fun handleResult(result: ScanResult) {
        val now = System.currentTimeMillis()
        val mac = result.device?.address ?: return
        val name = result.scanRecord?.deviceName
            ?: result.device?.name
            ?: "Unknown BLE"
        val mfgData = result.scanRecord?.getManufacturerSpecificData(PacketParser.COMPANY_ID_SILABS)
        val isEnvBoard = mfgData != null

        synchronized(radarMap) {
            radarMap[mac] = RadarDevice(
                macAddress = mac,
                name = name,
                rssi = result.rssi,
                isEnvBoard = isEnvBoard,
                rawManufacturerHex = PacketParser.toHexString(mfgData),
                lastSeenMs = now
            )
            publishSortedRadarLocked()
        }

        if (mfgData != null) {
            PacketParser.parse(mfgData, name, mac, result.rssi, now)?.let { packet ->
                _sensorPackets.tryEmit(packet)
            }
        }
    }

    @SuppressLint("MissingPermission")
    fun startScanning() {
        if (scanCycleJob?.isActive == true) return
        val adapter = bluetoothManager.adapter
        if (adapter == null || !adapter.isEnabled) {
            _scanStatusMessage.value = "Vui lòng bật Bluetooth để quét thiết bị"
            _isScanning.value = false
            return
        }
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.R && !isLocationEnabled()) {
            _scanStatusMessage.value = "⚠️ Android ≤ 11 cần bật công tắc Vị trí (GPS) để quét BLE!"
        } else {
            _scanStatusMessage.value = null
        }

        val scanner = adapter.bluetoothLeScanner
        if (scanner == null) {
            _scanStatusMessage.value = "Không lấy được BluetoothLeScanner"
            return
        }

        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .setLegacy(false)
            .build()

        scanCycleJob = scope.launch {
            while (isActive) {
                val started = runCatching { scanner.startScan(null, settings, scanCallback) }
                    .onSuccess { _isScanning.value = true }
                    .onFailure {
                        _isScanning.value = false
                        _scanStatusMessage.value = "Thiếu quyền BLE Scan: ${it.message}"
                    }
                    .isSuccess

                if (!started) break

                delay(SCAN_WINDOW_MS)
                runCatching { scanner.stopScan(scanCallback) }
                _isScanning.value = false
                delay(REST_WINDOW_MS)
            }
            scanCycleJob = null
        }

        if (pruneJob?.isActive != true) {
            pruneJob = scope.launch {
                while (isActive) {
                    delay(5_000L)
                    val cutoff = System.currentTimeMillis() - STALE_DEVICE_MS
                    synchronized(radarMap) {
                        val removed = radarMap.entries.removeAll { it.value.lastSeenMs < cutoff }
                        if (removed) publishSortedRadarLocked()
                    }
                }
            }
        }
    }

    @SuppressLint("MissingPermission")
    fun stopScanning() {
        scanCycleJob?.cancel()
        scanCycleJob = null
        pruneJob?.cancel()
        pruneJob = null
        runCatching { bluetoothManager.adapter?.bluetoothLeScanner?.stopScan(scanCallback) }
        _isScanning.value = false
    }

    private fun publishSortedRadarLocked() {
        _radarDevices.value = radarMap.values.sortedWith(
            compareByDescending<RadarDevice> { it.isEnvBoard }
                .thenByDescending { it.rssi }
        )
    }
}
