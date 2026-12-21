package com.hcmus.bleenvmonitor.data.local

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import kotlinx.coroutines.flow.Flow

@Dao
interface SensorDao {

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun insert(record: SensorEntity)

    @Query("SELECT * FROM sensor_records ORDER BY timestamp DESC LIMIT :limit")
    fun observeRecent(limit: Int = 200): Flow<List<SensorEntity>>

    @Query("SELECT * FROM sensor_records WHERE session_id = :sessionId ORDER BY timestamp ASC")
    fun observeBySession(sessionId: String): Flow<List<SensorEntity>>

    @Query("SELECT * FROM sensor_records ORDER BY timestamp ASC")
    suspend fun getAllForExport(): List<SensorEntity>

    @Query("DELETE FROM sensor_records")
    suspend fun clearAll()
}
