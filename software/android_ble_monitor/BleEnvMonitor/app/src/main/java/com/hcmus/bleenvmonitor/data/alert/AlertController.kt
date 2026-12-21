package com.hcmus.bleenvmonitor.data.alert

import android.content.Context
import android.os.Build
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager

/**
 * Triggers haptic warning with a 10-second cooldown when temperature exceeds threshold.
 */
class AlertController(context: Context) {

    companion object {
        private const val COOLDOWN_MS = 10_000L
    }

    private val vibrator: Vibrator? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
        val vm = context.getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as? VibratorManager
        vm?.defaultVibrator
    } else {
        @Suppress("DEPRECATION")
        context.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
    }

    private var lastVibratedMs = 0L

    fun checkAndTrigger(tempC: Float, thresholdC: Float, enabled: Boolean, nowMs: Long = System.currentTimeMillis()) {
        if (!enabled || tempC <= thresholdC) return
        if (nowMs - lastVibratedMs < COOLDOWN_MS) return

        val vib = vibrator ?: return
        if (!vib.hasVibrator()) return

        lastVibratedMs = nowMs
        val pattern = longArrayOf(0L, 220L, 120L, 320L)
        vib.vibrate(VibrationEffect.createWaveform(pattern, -1))
    }
}
