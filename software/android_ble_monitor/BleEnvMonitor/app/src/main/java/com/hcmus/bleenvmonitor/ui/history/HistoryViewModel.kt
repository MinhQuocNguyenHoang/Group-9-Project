package com.hcmus.bleenvmonitor.ui.history

import android.content.Context
import android.content.Intent
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.viewModelScope
import com.hcmus.bleenvmonitor.data.export.CsvExporter
import com.hcmus.bleenvmonitor.data.local.SensorEntity
import com.hcmus.bleenvmonitor.data.repository.EnvRepository
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

class HistoryViewModel(private val repo: EnvRepository) : ViewModel() {

    private val _searchQuery = MutableStateFlow("")
    val searchQuery: StateFlow<String> = _searchQuery.asStateFlow()

    val filteredRecords: StateFlow<List<SensorEntity>> = combine(
        repo.recentRecords,
        _searchQuery
    ) { list, query ->
        val q = query.trim()
        if (q.isEmpty()) {
            list
        } else {
            list.filter {
                it.deviceName.contains(q, ignoreCase = true) ||
                    it.sessionId.contains(q, ignoreCase = true) ||
                    it.macAddress.contains(q, ignoreCase = true)
            }
        }
    }.stateIn(
        scope = viewModelScope,
        started = SharingStarted.WhileSubscribed(5_000),
        initialValue = emptyList()
    )

    private val _exportStatus = MutableStateFlow<String?>(null)
    val exportStatus: StateFlow<String?> = _exportStatus.asStateFlow()

    fun setSearchQuery(query: String) {
        _searchQuery.value = query
    }

    fun exportCsv(context: Context) {
        viewModelScope.launch {
            val all = withContext(Dispatchers.IO) { repo.getAllRecordsForExport() }
            val result = withContext(Dispatchers.IO) { CsvExporter.exportToDownloads(context, all) }
            _exportStatus.value = result.fold(
                onSuccess = { "Đã lưu vào Downloads/$it (${all.size} bản ghi)" },
                onFailure = { "Lỗi xuất CSV: ${it.message}" }
            )
        }
    }

    fun shareCsv(context: Context) {
        viewModelScope.launch {
            val all = withContext(Dispatchers.IO) { repo.getAllRecordsForExport() }
            val result = withContext(Dispatchers.IO) { CsvExporter.shareCsv(context, all) }
            result.fold(
                onSuccess = { sendIntent ->
                    _exportStatus.value = "Đang mở hộp thoại chia sẻ (${all.size} bản ghi)..."
                    context.startActivity(Intent.createChooser(sendIntent, "Chia sẻ tệp CSV qua"))
                },
                onFailure = { _exportStatus.value = "Lỗi chia sẻ CSV: ${it.message}" }
            )
        }
    }

    fun clearAll() {
        viewModelScope.launch {
            withContext(Dispatchers.IO) { repo.clearHistory() }
            _exportStatus.value = "Đã xóa sạch lịch sử Room SQLite"
        }
    }

    class Factory(private val repo: EnvRepository) : ViewModelProvider.Factory {
        @Suppress("UNCHECKED_CAST")
        override fun <T : ViewModel> create(modelClass: Class<T>): T = HistoryViewModel(repo) as T
    }
}
