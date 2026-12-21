package com.hcmus.bleenvmonitor.data.ble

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
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Built-in Multi-Device BLE Simulator matching PC C App's `sim` mode.
 * Encodes synthetic AHT20 + BMP280 values into authentic 8-byte Little-Endian 0x02FF frames
 * for 3 simulated IoT nodes + 1 standard BLE peripheral so Connect/Disconnect, Charts,
 * High-Temp Alerts, Room DB, and CSV Export can be tested offline without hardware.
 */
class BlePacketSimulator(private val scope: CoroutineScope) {

    companion object {
        const val SIM_PRIMARY_MAC = "84:FD:27:10:20:01"
        const val SIM_PRIMARY_NAME = "ENV_Node_01"
        const val SIM_BOARD2_MAC = "84:FD:27:10:20:02"
        const val SIM_BOARD2_NAME = "ENV_Node_02"
        const val SIM_BOARD3_MAC = "84:FD:27:10:20:03"
        const val SIM_BOARD3_NAME = "ENV_Node_03"
    }

    private val _isRunning = MutableStateFlow(false)
    val isRunning: StateFlow<Boolean> = _isRunning.asStateFlow()

    private val _spikeHighTemp = MutableStateFlow(false)
    val spikeHighTemp: StateFlow<Boolean> = _spikeHighTemp.asStateFlow()

    private val _packets = MutableSharedFlow<SensorPacket>(extraBufferCapacity = 64)
    val packets: SharedFlow<SensorPacket> = _packets.asSharedFlow()

    private val _simRadarDevices = MutableStateFlow<List<RadarDevice>>(emptyList())
    val simRadarDevices: StateFlow<List<RadarDevice>> = _simRadarDevices.asStateFlow()

    private var simJob: Job? = null
    private var tick = 0

    fun setRunning(enable: Boolean) {
        if (enable) start() else stop()
    }

    fun setSpikeHighTemp(enable: Boolean) {
        _spikeHighTemp.value = enable
    }

    private fun start() {
        if (simJob?.isActive == true) return
        _isRunning.value = true
        simJob = scope.launch {
            while (isActive) {
                emitStep(tick++)
                delay(1_000L)
            }
        }
    }

    private fun stop() {
        simJob?.cancel()
        simJob = null
        _isRunning.value = false
        _spikeHighTemp.value = false
        _simRadarDevices.value = emptyList()
    }

    private fun emitStep(step: Int) {
        val now = System.currentTimeMillis()
        val phase = step * 0.24

        val temp1 = if (_spikeHighTemp.value) 37.4f else 26.8f + (sin(phase) * 1.1).toFloat()
        val hum1 = 56.5f + (cos(phase * 0.7) * 4.5).toFloat()
        val rssi1 = -54 + (sin(phase) * 3).roundToInt()

        val temp2 = 27.9f + (cos(phase * 0.6) * 0.8).toFloat()
        val hum2 = 62.0f + (sin(phase * 0.5) * 3.5).toFloat()
        val rssi2 = -63 + (cos(phase * 0.8) * 3).roundToInt()

        val temp3 = 28.6f + (sin(phase * 0.4) * 0.7).toFloat()
        val hum3 = 51.0f + (cos(phase * 0.9) * 3.0).toFloat()
        val rssi3 = -71 + (sin(phase * 0.6) * 4).roundToInt()

        val b1Bytes = encodePayload(temp1, hum1, 1009.6f, temp1 + 0.16f)
        val b2Bytes = encodePayload(temp2, hum2, 1009.4f, temp2 + 0.14f)
        val b3Bytes = encodePayload(temp3, hum3, 1009.8f, temp3 + 0.19f)

        PacketParser.parse(b1Bytes, SIM_PRIMARY_NAME, SIM_PRIMARY_MAC, rssi1, now)?.let { _packets.tryEmit(it) }
        PacketParser.parse(b2Bytes, SIM_BOARD2_NAME, SIM_BOARD2_MAC, rssi2, now)?.let { _packets.tryEmit(it) }
        PacketParser.parse(b3Bytes, SIM_BOARD3_NAME, SIM_BOARD3_MAC, rssi3, now)?.let { _packets.tryEmit(it) }

        _simRadarDevices.value = listOf(
            RadarDevice(SIM_PRIMARY_MAC, SIM_PRIMARY_NAME, rssi1, true, PacketParser.toHexString(b1Bytes), now),
            RadarDevice(SIM_BOARD2_MAC, SIM_BOARD2_NAME, rssi2, true, PacketParser.toHexString(b2Bytes), now),
            RadarDevice(SIM_BOARD3_MAC, SIM_BOARD3_NAME, rssi3, true, PacketParser.toHexString(b3Bytes), now),
            RadarDevice("5C:F3:70:A1:B2:C3", "SmartBand_BLE", -84, false, "--", now)
        ).sortedWith(compareByDescending<RadarDevice> { it.isEnvBoard }.thenByDescending { it.rssi })
    }

    private fun encodePayload(ahtT: Float, ahtH: Float, bmpP: Float, bmpT: Float): ByteArray {
        return ByteBuffer.allocate(8)
            .order(ByteOrder.LITTLE_ENDIAN)
            .putShort((ahtT * 100f).roundToInt().toShort())
            .putShort(((ahtH * 100f).roundToInt() and 0xFFFF).toShort())
            .putShort(((bmpP * 10f).roundToInt() and 0xFFFF).toShort())
            .putShort((bmpT * 100f).roundToInt().toShort())
            .array()
    }
}
