package com.hcmus.bleenvmonitor

import android.Manifest
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.BluetoothSearching
import androidx.compose.material.icons.automirrored.filled.ShowChart
import androidx.compose.material.icons.filled.Dashboard
import androidx.compose.material.icons.filled.Storage
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.lifecycle.viewmodel.compose.viewModel
import com.hcmus.bleenvmonitor.data.repository.EnvRepository
import com.hcmus.bleenvmonitor.ui.analytics.AnalyticsScreen
import com.hcmus.bleenvmonitor.ui.analytics.AnalyticsViewModel
import com.hcmus.bleenvmonitor.ui.dashboard.DashboardScreen
import com.hcmus.bleenvmonitor.ui.dashboard.DashboardViewModel
import com.hcmus.bleenvmonitor.ui.history.HistoryScreen
import com.hcmus.bleenvmonitor.ui.history.HistoryViewModel
import com.hcmus.bleenvmonitor.ui.radar.RadarScreen
import com.hcmus.bleenvmonitor.ui.radar.RadarViewModel
import com.hcmus.bleenvmonitor.ui.theme.BleEnvMonitorTheme
import com.hcmus.bleenvmonitor.ui.theme.SlateBackground
import com.hcmus.bleenvmonitor.ui.theme.SlateSurface
import com.hcmus.bleenvmonitor.ui.theme.TextPrimary

class MainActivity : ComponentActivity() {

    private val permissionLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { grants ->
        val hasScan = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            grants[Manifest.permission.BLUETOOTH_SCAN] == true
        } else {
            grants[Manifest.permission.ACCESS_FINE_LOCATION] == true
        }
        if (hasScan) {
            (application as BleEnvApp).repository.startBleScan()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestBlePermissions()

        val repo = (application as BleEnvApp).repository
        setContent {
            BleEnvMonitorTheme {
                BleEnvMonitorRoot(repo)
            }
        }
    }

    private fun requestBlePermissions() {
        val permissions = buildList {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                // neverForLocation is declared in Manifest -> no GPS/Location permission needed on Android 12+
                add(Manifest.permission.BLUETOOTH_SCAN)
                add(Manifest.permission.BLUETOOTH_CONNECT)
                add(Manifest.permission.BLUETOOTH_ADVERTISE)
            } else {
                add(Manifest.permission.ACCESS_COARSE_LOCATION)
                add(Manifest.permission.ACCESS_FINE_LOCATION)
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                add(Manifest.permission.POST_NOTIFICATIONS)
            }
        }.toTypedArray()

        permissionLauncher.launch(permissions)
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun BleEnvMonitorRoot(repo: EnvRepository) {
    var selectedTab by rememberSaveable { mutableIntStateOf(0) }

    val dashboardVm: DashboardViewModel = viewModel(factory = DashboardViewModel.Factory(repo))
    val analyticsVm: AnalyticsViewModel = viewModel(factory = AnalyticsViewModel.Factory(repo))
    val radarVm: RadarViewModel = viewModel(factory = RadarViewModel.Factory(repo))
    val historyVm: HistoryViewModel = viewModel(factory = HistoryViewModel.Factory(repo))

    Scaffold(
        containerColor = SlateBackground,
        topBar = {
            TopAppBar(
                title = {
                    Text(
                        text = "BLE Environment Monitor",
                        fontWeight = FontWeight.Bold
                    )
                },
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = SlateSurface,
                    titleContentColor = TextPrimary
                )
            )
        },
        bottomBar = {
            NavigationBar(containerColor = SlateSurface) {
                NavigationBarItem(
                    selected = selectedTab == 0,
                    onClick = { selectedTab = 0 },
                    icon = { Icon(Icons.Default.Dashboard, contentDescription = "Home") },
                    label = { Text("Home") }
                )
                NavigationBarItem(
                    selected = selectedTab == 1,
                    onClick = { selectedTab = 1 },
                    icon = { Icon(Icons.AutoMirrored.Filled.ShowChart, contentDescription = "Charts") },
                    label = { Text("Charts") }
                )
                NavigationBarItem(
                    selected = selectedTab == 2,
                    onClick = { selectedTab = 2 },
                    icon = { Icon(Icons.AutoMirrored.Filled.BluetoothSearching, contentDescription = "Radar") },
                    label = { Text("Radar") }
                )
                NavigationBarItem(
                    selected = selectedTab == 3,
                    onClick = { selectedTab = 3 },
                    icon = { Icon(Icons.Default.Storage, contentDescription = "Database") },
                    label = { Text("Database") }
                )
            }
        }
    ) { innerPadding ->
        Box(modifier = Modifier.padding(innerPadding)) {
            when (selectedTab) {
                0 -> DashboardScreen(dashboardVm)
                1 -> AnalyticsScreen(analyticsVm)
                2 -> RadarScreen(radarVm)
                3 -> HistoryScreen(historyVm)
            }
        }
    }
}
