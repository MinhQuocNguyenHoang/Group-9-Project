#include "logger.h"
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <windows.h>

static FILE            *s_csv_fp   = NULL;
static FILE            *s_evt_fp   = NULL;
static CRITICAL_SECTION s_log_lock;
static bool             s_lock_init = false;

void logger_format_timestamp(char *out, size_t out_size)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(out, out_size, "%04u-%02u-%02u %02u:%02u:%02u.%03u",
             st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
}

bool logger_init(const char *csv_path, const char *event_path)
{
    if (!s_lock_init) {
        InitializeCriticalSection(&s_log_lock);
        s_lock_init = true;
    }

    EnterCriticalSection(&s_log_lock);

    bool need_header = true;
    FILE *check_fp = fopen(csv_path, "r");
    if (check_fp != NULL) {
        fseek(check_fp, 0, SEEK_END);
        if (ftell(check_fp) > 0) {
            need_header = false;
        }
        fclose(check_fp);
    }

    s_csv_fp = fopen(csv_path, "a");
    if ((s_csv_fp != NULL) && need_header) {
        fprintf(s_csv_fp,
                "timestamp,sample_id,aht_temp_c,aht_hum_pct,bmp_press_hpa,bmp_temp_c,bmp_alt_m,"
                "period_ms,ble_int_ms,filter_mode,sensor_mask,temp_alert,aht_ok,bmp_ok,payload_hex,payload_dec\n");
        fflush(s_csv_fp);
    }

    s_evt_fp = fopen(event_path, "a");
    LeaveCriticalSection(&s_log_lock);

    return (s_csv_fp != NULL) && (s_evt_fp != NULL);
}

void logger_close(void)
{
    if (!s_lock_init) {
        return;
    }
    EnterCriticalSection(&s_log_lock);
    if (s_csv_fp != NULL) {
        fclose(s_csv_fp);
        s_csv_fp = NULL;
    }
    if (s_evt_fp != NULL) {
        fclose(s_evt_fp);
        s_evt_fp = NULL;
    }
    LeaveCriticalSection(&s_log_lock);
    DeleteCriticalSection(&s_log_lock);
    s_lock_init = false;
}

void logger_write_sample(const sensor_sample_t *s)
{
    if ((s == NULL) || !s_lock_init) {
        return;
    }
    char ts[32];
    logger_format_timestamp(ts, sizeof(ts));

    EnterCriticalSection(&s_log_lock);
    if (s_csv_fp != NULL) {
        fprintf(s_csv_fp,
                "%s,%lu,%.2f,%.2f,%.2f,%.2f,%.2f,%lu,%lu,%u,%u,%d,%d,%d,%s,%s\n",
                ts,
                (unsigned long)s->sample_id,
                s->aht_temp,
                s->aht_hum,
                s->bmp_press,
                s->bmp_temp,
                s->bmp_alt,
                (unsigned long)s->sample_period_ms,
                (unsigned long)s->ble_adv_interval_ms,
                (unsigned int)s->filter_mode,
                (unsigned int)s->sensor_mask,
                s->temp_alert ? 1 : 0,
                s->aht_ok ? 1 : 0,
                s->bmp_ok ? 1 : 0,
                s->payload_hex,
                s->payload_dec);
        fflush(s_csv_fp);
    }
    LeaveCriticalSection(&s_log_lock);
}

void logger_write_event(const char *level, const char *fmt, ...)
{
    if (!s_lock_init) {
        return;
    }
    char ts[32];
    char msg[512];
    logger_format_timestamp(ts, sizeof(ts));

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    EnterCriticalSection(&s_log_lock);
    if (s_evt_fp != NULL) {
        fprintf(s_evt_fp, "[%s] [%s] %s\n", ts, level ? level : "INFO", msg);
        fflush(s_evt_fp);
    }
    LeaveCriticalSection(&s_log_lock);
}
