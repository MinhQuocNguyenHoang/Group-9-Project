package com.hcmus.bleenvmonitor.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

// Weather Dark Slate Palette (PDF v2.0)
val SlateBackground = Color(0xFF0F172A)
val SlateSurface = Color(0xFF1E293B)
val EmeraldAccent = Color(0xFF10B981)
val SkyPressureAccent = Color(0xFF38BDF8)
val AmberModerate = Color(0xFFF59E0B)
val RedAlert = Color(0xFFEF4444)
val TextPrimary = Color(0xFFF8FAFC)
val TextSecondary = Color(0xFF94A3B8)

private val WeatherDarkColorScheme = darkColorScheme(
    primary = EmeraldAccent,
    secondary = SkyPressureAccent,
    tertiary = AmberModerate,
    error = RedAlert,
    background = SlateBackground,
    surface = SlateSurface,
    onBackground = TextPrimary,
    onSurface = TextPrimary
)

@Composable
fun BleEnvMonitorTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = WeatherDarkColorScheme,
        content = content
    )
}
