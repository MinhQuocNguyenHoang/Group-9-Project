#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include "cloud_sync.h"
#include "logger.h"
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define SYNC_BATCH_SIZE         20
#define HTTP_RESP_BUF_MAX       (256 * 1024)

static CRITICAL_SECTION s_cs_lock;
static bool             s_cs_lock_init = false;
static HANDLE           s_sync_thread  = NULL;
static HANDLE           s_wake_event   = NULL;
static volatile bool    s_sync_running = false;
static cloud_config_t   s_cfg;
static cloud_status_t   s_status;

/* -------------------------------------------------------------------------- */
/* Tiện ích JSON & URL encoding tối giản (thuần C, không phụ thuộc thư viện)  */
/* -------------------------------------------------------------------------- */
static void json_escape(const char *src, char *dst, size_t dst_size)
{
    size_t j = 0;
    for (size_t i = 0; (src != NULL) && (src[i] != '\0') && (j + 2U < dst_size); i++) {
        char c = src[i];
        if ((c == '"') || (c == '\\')) {
            dst[j++] = '\\';
            dst[j++] = c;
        } else if ((unsigned char)c >= 0x20U) {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

static void url_encode(const char *src, char *dst, size_t dst_size)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; (src != NULL) && (src[i] != '\0') && (j + 4U < dst_size); i++) {
        unsigned char c = (unsigned char)src[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            dst[j++] = (char)c;
        } else {
            dst[j++] = '%';
            dst[j++] = hex[(c >> 4) & 0x0FU];
            dst[j++] = hex[c & 0x0FU];
        }
    }
    dst[j] = '\0';
}

/* -------------------------------------------------------------------------- */
/* Gửi HTTP/HTTPS Request qua WinHTTP (hỗ trợ cả TLS Cloud & localhost API)   */
/* -------------------------------------------------------------------------- */
typedef struct {
    bool   transport_ok;
    DWORD  status_code;
    char   content_range[64];
    char  *body;
    size_t body_len;
} http_result_t;

static void http_result_free(http_result_t *r)
{
    if (r && r->body) {
        free(r->body);
        r->body = NULL;
        r->body_len = 0;
    }
}

static bool parse_base_url(const char *base_url,
                           wchar_t *host_out, size_t host_cap,
                           INTERNET_PORT *port_out,
                           bool *is_https_out,
                           char *base_path_out, size_t path_cap)
{
    if ((base_url == NULL) || (base_url[0] == '\0')) return false;

    const char *p = base_url;
    bool is_https = true;
    if (strncmp(p, "https://", 8) == 0) {
        is_https = true;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        is_https = false;
        p += 7;
    } else {
        is_https = true;
    }

    const char *slash = strchr(p, '/');
    char hostport[128] = {0};
    if (slash != NULL) {
        size_t n = (size_t)(slash - p);
        if (n >= sizeof(hostport)) n = sizeof(hostport) - 1U;
        memcpy(hostport, p, n);
        snprintf(base_path_out, path_cap, "%s", slash);
    } else {
        snprintf(hostport, sizeof(hostport), "%s", p);
        base_path_out[0] = '\0';
    }

    /* Xóa dấu '/' thừa ở cuối base_path */
    size_t plen = strlen(base_path_out);
    while ((plen > 0U) && (base_path_out[plen - 1U] == '/')) {
        base_path_out[--plen] = '\0';
    }

    char host_a[128] = {0};
    INTERNET_PORT port = is_https ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT;
    char *colon = strchr(hostport, ':');
    if (colon != NULL) {
        size_t n = (size_t)(colon - hostport);
        if (n >= sizeof(host_a)) n = sizeof(host_a) - 1U;
        memcpy(host_a, hostport, n);
        unsigned long pv = strtoul(colon + 1, NULL, 10);
        if ((pv > 0UL) && (pv <= 65535UL)) {
            port = (INTERNET_PORT)pv;
        }
    } else {
        snprintf(host_a, sizeof(host_a), "%s", hostport);
    }

    if (host_a[0] == '\0') return false;
    MultiByteToWideChar(CP_UTF8, 0, host_a, -1, host_out, (int)host_cap);
    *port_out     = port;
    *is_https_out = is_https;
    return true;
}

static bool winhttp_request(const cloud_config_t *cfg,
                            const wchar_t *method,
                            const char *endpoint_and_query,
                            const char *prefer_header,
                            const char *json_body,
                            http_result_t *res)
{
    memset(res, 0, sizeof(*res));
    if ((cfg == NULL) || (cfg->base_url[0] == '\0')) {
        return false;
    }

    wchar_t host[128] = {0};
    char base_path[128] = {0};
    INTERNET_PORT port = 443;
    bool is_https = true;
    if (!parse_base_url(cfg->base_url, host, 128, &port, &is_https, base_path, sizeof(base_path))) {
        return false;
    }

    char full_path_a[1024];
    snprintf(full_path_a, sizeof(full_path_a), "%s%s", base_path, endpoint_and_query);
    wchar_t full_path_w[1024];
    MultiByteToWideChar(CP_UTF8, 0, full_path_a, -1, full_path_w, 1024);

    HINTERNET hSession = WinHttpOpen(L"EFR32Monitor-PCApp/1.0",
                                     WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;

    WinHttpSetTimeouts(hSession, 5000, 5000, 6000, 8000);

    HINTERNET hConnect = WinHttpConnect(hSession, host, port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD flags = is_https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, method, full_path_w,
                                            NULL, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    bool is_sb_new_key = (strncmp(cfg->api_key, "sb_publishable_", 15) == 0) ||
                         (strncmp(cfg->api_key, "sb_secret_", 10) == 0);

    char headers_a[1536];
    if (is_sb_new_key) {
        snprintf(headers_a, sizeof(headers_a),
                 "apikey: %s\r\n"
                 "Content-Type: application/json\r\n"
                 "Accept: application/json\r\n"
                 "%s%s%s",
                 cfg->api_key,
                 prefer_header ? "Prefer: " : "",
                 prefer_header ? prefer_header : "",
                 prefer_header ? "\r\n" : "");
    } else {
        snprintf(headers_a, sizeof(headers_a),
                 "apikey: %s\r\n"
                 "Authorization: Bearer %s\r\n"
                 "Content-Type: application/json\r\n"
                 "Accept: application/json\r\n"
                 "%s%s%s",
                 cfg->api_key,
                 cfg->api_key,
                 prefer_header ? "Prefer: " : "",
                 prefer_header ? prefer_header : "",
                 prefer_header ? "\r\n" : "");
    }

    wchar_t headers_w[1536];
    MultiByteToWideChar(CP_UTF8, 0, headers_a, -1, headers_w, 1536);

    DWORD body_len = (json_body != NULL) ? (DWORD)strlen(json_body) : 0U;
    BOOL ok = WinHttpSendRequest(hRequest,
                                 headers_w, (DWORD)-1L,
                                 (LPVOID)(body_len ? json_body : WINHTTP_NO_REQUEST_DATA),
                                 body_len, body_len, 0);
    if (ok) {
        ok = WinHttpReceiveResponse(hRequest, NULL);
    }

    if (ok) {
        res->transport_ok = true;
        DWORD status_size = sizeof(res->status_code);
        WinHttpQueryHeaders(hRequest,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX,
                            &res->status_code, &status_size, WINHTTP_NO_HEADER_INDEX);

        wchar_t cr_w[64] = {0};
        DWORD cr_len = sizeof(cr_w);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CUSTOM, L"Content-Range",
                                cr_w, &cr_len, WINHTTP_NO_HEADER_INDEX)) {
            WideCharToMultiByte(CP_UTF8, 0, cr_w, -1, res->content_range, sizeof(res->content_range), NULL, NULL);
        }

        size_t cap = 4096;
        res->body = (char *)malloc(cap);
        if (res->body != NULL) {
            res->body[0] = '\0';
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && (avail > 0)) {
                if ((res->body_len + avail + 1U) > HTTP_RESP_BUF_MAX) {
                    break;
                }
                if ((res->body_len + avail + 1U) > cap) {
                    size_t new_cap = cap * 2U;
                    while (new_cap < (res->body_len + avail + 1U)) new_cap *= 2U;
                    char *nb = (char *)realloc(res->body, new_cap);
                    if (!nb) break;
                    res->body = nb;
                    cap = new_cap;
                }
                DWORD read_now = 0;
                if (!WinHttpReadData(hRequest, res->body + res->body_len, avail, &read_now) || (read_now == 0)) {
                    break;
                }
                res->body_len += read_now;
                res->body[res->body_len] = '\0';
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return res->transport_ok;
}

/* -------------------------------------------------------------------------- */
/* Đọc / ghi file cloud_config.ini                                            */
/* -------------------------------------------------------------------------- */
void cloud_config_load(const char *ini_path, cloud_config_t *cfg)
{
    if (cfg == NULL) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = false;
    snprintf(cfg->device_id, sizeof(cfg->device_id), "Nhom10_ENV");
    cfg->sync_interval_s = 3;

    FILE *fp = fopen(ini_path ? ini_path : "cloud_config.ini", "r");
    if (!fp) return;

    char line[768];
    while (fgets(line, sizeof(line), fp) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "enabled=", 8) == 0) {
            cfg->enabled = (atoi(line + 8) != 0);
        } else if (strncmp(line, "base_url=", 9) == 0) {
            snprintf(cfg->base_url, sizeof(cfg->base_url), "%s", line + 9);
        } else if (strncmp(line, "api_key=", 8) == 0) {
            snprintf(cfg->api_key, sizeof(cfg->api_key), "%s", line + 8);
        } else if (strncmp(line, "device_id=", 10) == 0) {
            snprintf(cfg->device_id, sizeof(cfg->device_id), "%s", line + 10);
        } else if (strncmp(line, "sync_interval_s=", 16) == 0) {
            int v = atoi(line + 16);
            if ((v >= 1) && (v <= 300)) cfg->sync_interval_s = v;
        }
    }
    fclose(fp);
}

bool cloud_config_save(const char *ini_path, const cloud_config_t *cfg)
{
    if (cfg == NULL) return false;
    FILE *fp = fopen(ini_path ? ini_path : "cloud_config.ini", "w");
    if (!fp) return false;
    fprintf(fp, "enabled=%d\n", cfg->enabled ? 1 : 0);
    fprintf(fp, "base_url=%s\n", cfg->base_url);
    fprintf(fp, "api_key=%s\n", cfg->api_key);
    fprintf(fp, "device_id=%s\n", cfg->device_id);
    fprintf(fp, "sync_interval_s=%d\n", cfg->sync_interval_s > 0 ? cfg->sync_interval_s : 3);
    fclose(fp);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Đẩy 1 lô bản ghi chưa đồng bộ (synced=0) lên Cloud                         */
/* -------------------------------------------------------------------------- */
static void sync_pending_batch(const cloud_config_t *cfg)
{
    if ((cfg == NULL) || !cfg->enabled || (cfg->base_url[0] == '\0')) {
        EnterCriticalSection(&s_cs_lock);
        s_status.state = CLOUD_STATE_DISABLED;
        snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                 "Chua bat dong bo Cloud (luu cuc bo SQLite)");
        LeaveCriticalSection(&s_cs_lock);
        return;
    }

    db_reading_row_t rows[SYNC_BATCH_SIZE];
    int n = db_fetch_pending_readings(rows, SYNC_BATCH_SIZE);
    if (n > 0) {
        size_t jcap = (size_t)n * 560U + 64U;
        char *json = (char *)malloc(jcap);
        if (json != NULL) {
            size_t pos = 0;
            json[pos++] = '[';
            int64_t ids[SYNC_BATCH_SIZE];

            for (int i = 0; i < n; i++) {
                ids[i] = rows[i].id;
                char uid_e[128], dev_e[64], ts_e[64], phex_e[64], pdec_e[80];
                json_escape(rows[i].record_uid,  uid_e,  sizeof(uid_e));
                json_escape(rows[i].device_id,   dev_e,  sizeof(dev_e));
                json_escape(rows[i].recorded_at, ts_e,   sizeof(ts_e));
                json_escape(rows[i].payload_hex, phex_e, sizeof(phex_e));
                json_escape(rows[i].payload_dec, pdec_e, sizeof(pdec_e));

                pos += (size_t)snprintf(json + pos, jcap - pos,
                    "%s{\"record_uid\":\"%s\",\"device_id\":\"%s\",\"recorded_at\":\"%s\","
                    "\"sample_id\":%lu,\"aht_temp\":%.2f,\"aht_hum\":%.2f,"
                    "\"bmp_press\":%.2f,\"bmp_temp\":%.2f,\"bmp_alt\":%.2f,"
                    "\"sample_period_ms\":%lu,\"ble_adv_interval_ms\":%lu,"
                    "\"filter_mode\":%u,\"sensor_mask\":%u,"
                    "\"temp_alert\":%d,\"aht_ok\":%d,\"bmp_ok\":%d,"
                    "\"payload_hex\":\"%s\",\"payload_dec\":\"%s\"}",
                    (i > 0) ? "," : "",
                    uid_e, dev_e, ts_e,
                    (unsigned long)rows[i].sample_id,
                    rows[i].aht_temp, rows[i].aht_hum,
                    rows[i].bmp_press, rows[i].bmp_temp, rows[i].bmp_alt,
                    (unsigned long)rows[i].sample_period_ms,
                    (unsigned long)rows[i].ble_adv_interval_ms,
                    (unsigned int)rows[i].filter_mode,
                    (unsigned int)rows[i].sensor_mask,
                    rows[i].temp_alert ? 1 : 0,
                    rows[i].aht_ok ? 1 : 0,
                    rows[i].bmp_ok ? 1 : 0,
                    phex_e, pdec_e);
            }
            json[pos++] = ']';
            json[pos]   = '\0';

            http_result_t res;
            bool sent = winhttp_request(cfg, L"POST",
                                        "/rest/v1/sensor_readings?on_conflict=record_uid",
                                        "resolution=ignore-duplicates,return=minimal",
                                        json, &res);
            free(json);

            if (sent && ((res.status_code == 200) || (res.status_code == 201) || (res.status_code == 204))) {
                db_mark_readings_synced(ids, n);
                EnterCriticalSection(&s_cs_lock);
                bool recovered = (s_status.state == CLOUD_STATE_OFFLINE_RETRY);
                s_status.state = CLOUD_STATE_ONLINE;
                s_status.total_uploaded += (uint32_t)n;
                snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                         "Da dong bo thanh cong %d ban ghi len Cloud (HTTP %lu)",
                         n, (unsigned long)res.status_code);
                LeaveCriticalSection(&s_cs_lock);
                if (recovered) {
                    logger_write_event("CLOUD", "Da phuc hoi mang va day bu %d ban ghi len Cloud!", n);
                }
            } else if (sent && ((res.status_code == 401) || (res.status_code == 403))) {
                EnterCriticalSection(&s_cs_lock);
                s_status.state = CLOUD_STATE_AUTH_ERROR;
                snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                         "Loi xac thuc API Key (HTTP %lu) - kiem tra lai Key/RLS",
                         (unsigned long)res.status_code);
                LeaveCriticalSection(&s_cs_lock);
                logger_write_event("CLOUD", "Auth error HTTP %lu", (unsigned long)res.status_code);
            } else {
                db_increment_readings_retry(ids, n);
                EnterCriticalSection(&s_cs_lock);
                s_status.state = CLOUD_STATE_OFFLINE_RETRY;
                s_status.retry_failures++;
                if (sent && (res.status_code == 400) && (res.body != NULL) &&
                    ((strstr(res.body, "payload_hex") != NULL) || (strstr(res.body, "payload_dec") != NULL))) {
                    snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                             "Thieu cot payload_hex/payload_dec tren Supabase -> chay lai supabase_schema.sql!");
                } else if (sent) {
                    snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                             "Loi Cloud HTTP %lu -> luu dem SQLite & tu retry",
                             (unsigned long)res.status_code);
                } else {
                    snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                             "Mat mang / khong ket noi duoc Cloud -> luu dem SQLite & tu retry");
                }
                LeaveCriticalSection(&s_cs_lock);
                if (sent && (res.status_code >= 400)) {
                    logger_write_event("CLOUD", "Sync failed HTTP %lu: %.180s",
                                       (unsigned long)res.status_code,
                                       res.body ? res.body : "");
                }
            }
            http_result_free(&res);
        }
    } else {
        /* Khi khong co ban ghi cho day (Pending=0), tu dong kiem tra ket noi de len ONLINE */
        EnterCriticalSection(&s_cs_lock);
        cloud_state_t cur_state = s_status.state;
        LeaveCriticalSection(&s_cs_lock);

        if (cur_state != CLOUD_STATE_ONLINE) {
            http_result_t probe;
            bool ok = winhttp_request(cfg, L"GET",
                                      "/rest/v1/sensor_readings?select=id&limit=1",
                                      NULL, NULL, &probe);
            EnterCriticalSection(&s_cs_lock);
            if (ok && ((probe.status_code == 200) || (probe.status_code == 206))) {
                s_status.state = CLOUD_STATE_ONLINE;
                snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                         "Cloud ONLINE (da dong bo het ban ghi)");
            } else if (ok && ((probe.status_code == 401) || (probe.status_code == 403))) {
                s_status.state = CLOUD_STATE_AUTH_ERROR;
                snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                         "Loi xac thuc API Key (HTTP %lu) - kiem tra lai Key/RLS",
                         (unsigned long)probe.status_code);
            } else {
                s_status.state = CLOUD_STATE_OFFLINE_RETRY;
                if (ok) {
                    snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                             "Loi Cloud HTTP %lu -> dang tu retry",
                             (unsigned long)probe.status_code);
                } else {
                    snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                             "Mat mang / khong ket noi duoc Cloud -> dang tu retry");
                }
            }
            LeaveCriticalSection(&s_cs_lock);
            http_result_free(&probe);
        }
    }

    /* Đồng bộ thêm bảng sự kiện system_events nếu đang ONLINE */
    db_event_row_t evts[10];
    int ne = db_fetch_pending_events(evts, 10);
    if (ne > 0) {
        size_t ecap = (size_t)ne * 420U + 64U;
        char *ej = (char *)malloc(ecap);
        if (ej != NULL) {
            size_t pos = 0;
            ej[pos++] = '[';
            int64_t eids[10];
            for (int i = 0; i < ne; i++) {
                eids[i] = evts[i].id;
                char u[128], d[64], t[64], l[32], m[320];
                json_escape(evts[i].event_uid,  u, sizeof(u));
                json_escape(evts[i].device_id,  d, sizeof(d));
                json_escape(evts[i].created_at, t, sizeof(t));
                json_escape(evts[i].level,      l, sizeof(l));
                json_escape(evts[i].message,    m, sizeof(m));
                pos += (size_t)snprintf(ej + pos, ecap - pos,
                    "%s{\"event_uid\":\"%s\",\"device_id\":\"%s\",\"created_at\":\"%s\",\"level\":\"%s\",\"message\":\"%s\"}",
                    (i > 0) ? "," : "", u, d, t, l, m);
            }
            ej[pos++] = ']';
            ej[pos]   = '\0';

            http_result_t eres;
            bool ok = winhttp_request(cfg, L"POST",
                                      "/rest/v1/system_events?on_conflict=event_uid",
                                      "resolution=ignore-duplicates,return=minimal",
                                      ej, &eres);
            free(ej);
            if (ok && ((eres.status_code == 200) || (eres.status_code == 201) || (eres.status_code == 204))) {
                db_mark_events_synced(eids, ne);
            }
            http_result_free(&eres);
        }
    }
}

static DWORD WINAPI cloud_sync_worker(LPVOID param)
{
    (void)param;
    while (s_sync_running) {
        cloud_config_t cfg_copy;
        EnterCriticalSection(&s_cs_lock);
        cfg_copy = s_cfg;
        LeaveCriticalSection(&s_cs_lock);

        sync_pending_batch(&cfg_copy);

        DWORD wait_ms = (DWORD)((cfg_copy.sync_interval_s > 0 ? cfg_copy.sync_interval_s : 3) * 1000);
        WaitForSingleObject(s_wake_event, wait_ms);
    }
    return 0;
}

void cloud_sync_start(const cloud_config_t *initial_cfg)
{
    if (!s_cs_lock_init) {
        InitializeCriticalSection(&s_cs_lock);
        s_cs_lock_init = true;
    }
    EnterCriticalSection(&s_cs_lock);
    memset(&s_status, 0, sizeof(s_status));
    if (initial_cfg) s_cfg = *initial_cfg;
    s_status.state = s_cfg.enabled ? CLOUD_STATE_OFFLINE_RETRY : CLOUD_STATE_DISABLED;
    snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
             s_cfg.enabled ? "San sang dong bo Cloud" : "Chua bat dong bo Cloud");
    LeaveCriticalSection(&s_cs_lock);

    s_wake_event   = CreateEventA(NULL, FALSE, FALSE, NULL);
    s_sync_running = true;
    s_sync_thread  = CreateThread(NULL, 0, cloud_sync_worker, NULL, 0, NULL);
}

void cloud_sync_stop(void)
{
    s_sync_running = false;
    if (s_wake_event) SetEvent(s_wake_event);
    if (s_sync_thread) {
        WaitForSingleObject(s_sync_thread, 4000);
        CloseHandle(s_sync_thread);
        s_sync_thread = NULL;
    }
    if (s_wake_event) {
        CloseHandle(s_wake_event);
        s_wake_event = NULL;
    }
    if (s_cs_lock_init) {
        DeleteCriticalSection(&s_cs_lock);
        s_cs_lock_init = false;
    }
}

void cloud_sync_update_config(const cloud_config_t *cfg)
{
    if (!cfg || !s_cs_lock_init) return;
    EnterCriticalSection(&s_cs_lock);
    s_cfg = *cfg;
    if (!cfg->enabled) {
        s_status.state = CLOUD_STATE_DISABLED;
        snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg),
                 "Da tat dong bo Cloud (chay che do Offline SQLite)");
    }
    LeaveCriticalSection(&s_cs_lock);
    if (s_wake_event) SetEvent(s_wake_event);
}

void cloud_sync_get_config(cloud_config_t *out)
{
    if (!out || !s_cs_lock_init) return;
    EnterCriticalSection(&s_cs_lock);
    *out = s_cfg;
    LeaveCriticalSection(&s_cs_lock);
}

void cloud_sync_get_status(cloud_status_t *out)
{
    if (!out || !s_cs_lock_init) return;
    EnterCriticalSection(&s_cs_lock);
    *out = s_status;
    LeaveCriticalSection(&s_cs_lock);
}

void cloud_sync_trigger_now(void)
{
    if (s_wake_event) SetEvent(s_wake_event);
}

/* -------------------------------------------------------------------------- */
/* Kiểm tra kết nối & xác thực API Key                                        */
/* -------------------------------------------------------------------------- */
bool cloud_test_connection(const cloud_config_t *cfg, char *msg_out, size_t msg_size)
{
    if ((cfg == NULL) || (cfg->base_url[0] == '\0')) {
        snprintf(msg_out, msg_size, "Chua nhap Cloud URL (vd: https://xxxx.supabase.co)");
        return false;
    }
    http_result_t res;
    bool ok = winhttp_request(cfg, L"GET",
                              "/rest/v1/sensor_readings?select=id&limit=1",
                              "count=exact", NULL, &res);
    bool passed = false;
    if (!ok) {
        snprintf(msg_out, msg_size, "Khong the ket noi toi server (kiem tra mang/URL).");
    } else if ((res.status_code == 200) || (res.status_code == 206)) {
        snprintf(msg_out, msg_size, "KET NOI & XAC THUC THANH CONG (HTTP %lu, Range: %s)",
                 (unsigned long)res.status_code,
                 res.content_range[0] ? res.content_range : "OK");
        passed = true;
    } else if ((res.status_code == 401) || (res.status_code == 403)) {
        snprintf(msg_out, msg_size, "Loi xac thuc API Key / RLS (HTTP %lu).", (unsigned long)res.status_code);
    } else if (res.status_code == 404) {
        snprintf(msg_out, msg_size, "Chua tao bang sensor_readings tren Supabase (HTTP 404). Hay chay supabase_schema.sql!");
    } else {
        snprintf(msg_out, msg_size, "Server tra ve HTTP %lu.", (unsigned long)res.status_code);
    }

    if (s_cs_lock_init) {
        EnterCriticalSection(&s_cs_lock);
        if (passed) s_status.state = CLOUD_STATE_ONLINE;
        else if (ok && (res.status_code == 401 || res.status_code == 403)) s_status.state = CLOUD_STATE_AUTH_ERROR;
        else s_status.state = CLOUD_STATE_OFFLINE_RETRY;
        snprintf(s_status.last_status_msg, sizeof(s_status.last_status_msg), "%s", msg_out);
        LeaveCriticalSection(&s_cs_lock);
    }

    http_result_free(&res);
    return passed;
}

/* -------------------------------------------------------------------------- */
/* Bộ giải mã JSON mảng object trả về từ Supabase PostgREST                   */
/* -------------------------------------------------------------------------- */
static bool json_extract_str(const char *obj, const char *key, char *out, size_t out_size)
{
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(obj, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return false;
    p++;
    size_t i = 0;
    while (*p && (*p != '"') && (i + 1U < out_size)) {
        if (*p == '\\' && p[1] != '\0') p++;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return true;
}

static bool json_extract_num(const char *obj, const char *key, double *out)
{
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(obj, pat);
    if (!p) return false;
    p = strchr(p + strlen(pat), ':');
    if (!p) return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (strncmp(p, "null", 4) == 0) return false;
    char *endp = NULL;
    double v = strtod(p, &endp);
    if (endp == p) return false;
    *out = v;
    return true;
}

bool cloud_query_readings(const cloud_config_t *cfg,
                          const char *from_ts,
                          const char *to_ts,
                          db_sensor_filter_t filter,
                          int limit,
                          db_query_result_t *out,
                          char *err_msg,
                          size_t err_size)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!cfg || (cfg->base_url[0] == '\0') || !out) {
        if (err_msg) snprintf(err_msg, err_size, "Chua cau hinh Cloud URL.");
        return false;
    }
    if ((limit <= 0) || (limit > DB_MAX_QUERY_ROWS)) limit = DB_MAX_QUERY_ROWS;

    char query[768];
    snprintf(query, sizeof(query),
             "/rest/v1/sensor_readings?select=*&order=recorded_at.desc&limit=%d", limit);

    if (from_ts && from_ts[0] != '\0') {
        char enc[128];
        url_encode(from_ts, enc, sizeof(enc));
        strncat(query, "&recorded_at=gte.", sizeof(query) - strlen(query) - 1U);
        strncat(query, enc, sizeof(query) - strlen(query) - 1U);
    }
    if (to_ts && to_ts[0] != '\0') {
        char enc[128];
        url_encode(to_ts, enc, sizeof(enc));
        strncat(query, "&recorded_at=lte.", sizeof(query) - strlen(query) - 1U);
        strncat(query, enc, sizeof(query) - strlen(query) - 1U);
    }

    switch (filter) {
        case DB_FILTER_AHT_OK:     strncat(query, "&aht_ok=eq.1",     sizeof(query) - strlen(query) - 1U); break;
        case DB_FILTER_BMP_OK:     strncat(query, "&bmp_ok=eq.1",     sizeof(query) - strlen(query) - 1U); break;
        case DB_FILTER_ALERT_ONLY: strncat(query, "&temp_alert=eq.1", sizeof(query) - strlen(query) - 1U); break;
        default: break;
    }

    http_result_t res;
    bool ok = winhttp_request(cfg, L"GET", query, NULL, NULL, &res);
    if (!ok) {
        if (err_msg) snprintf(err_msg, err_size, "Khong ket noi duoc toi Cloud Server.");
        http_result_free(&res);
        return false;
    }
    if ((res.status_code != 200) && (res.status_code != 206)) {
        if (err_msg) snprintf(err_msg, err_size, "Cloud truy van that bai (HTTP %lu).", (unsigned long)res.status_code);
        http_result_free(&res);
        return false;
    }

    const char *p = res.body;
    while (p && (out->count < DB_MAX_QUERY_ROWS)) {
        const char *ob = strchr(p, '{');
        if (!ob) break;
        const char *cb = strchr(ob, '}');
        if (!cb) break;

        size_t olen = (size_t)(cb - ob + 1);
        char obj[1536];
        if (olen >= sizeof(obj)) olen = sizeof(obj) - 1U;
        memcpy(obj, ob, olen);
        obj[olen] = '\0';

        db_reading_row_t *r = &out->rows[out->count];
        memset(r, 0, sizeof(*r));
        double v = 0.0;
        if (json_extract_num(obj, "id", &v))                  r->id = (int64_t)v;
        json_extract_str(obj, "record_uid",  r->record_uid,  sizeof(r->record_uid));
        json_extract_str(obj, "device_id",   r->device_id,   sizeof(r->device_id));
        json_extract_str(obj, "recorded_at", r->recorded_at, sizeof(r->recorded_at));
        if (json_extract_num(obj, "sample_id", &v))           r->sample_id = (uint32_t)v;
        if (json_extract_num(obj, "aht_temp", &v))            r->aht_temp  = (float)v;
        if (json_extract_num(obj, "aht_hum", &v))             r->aht_hum   = (float)v;
        if (json_extract_num(obj, "bmp_press", &v))           r->bmp_press = (float)v;
        if (json_extract_num(obj, "bmp_temp", &v))            r->bmp_temp  = (float)v;
        if (json_extract_num(obj, "bmp_alt", &v))             r->bmp_alt   = (float)v;
        if (json_extract_num(obj, "sample_period_ms", &v))    r->sample_period_ms    = (uint32_t)v;
        if (json_extract_num(obj, "ble_adv_interval_ms", &v)) r->ble_adv_interval_ms = (uint32_t)v;
        if (json_extract_num(obj, "filter_mode", &v))         r->filter_mode = (uint8_t)v;
        if (json_extract_num(obj, "sensor_mask", &v))         r->sensor_mask = (uint8_t)v;
        if (json_extract_num(obj, "temp_alert", &v))          r->temp_alert  = (v != 0.0);
        if (json_extract_num(obj, "aht_ok", &v))              r->aht_ok      = (v != 0.0);
        if (json_extract_num(obj, "bmp_ok", &v))              r->bmp_ok      = (v != 0.0);
        json_extract_str(obj, "payload_hex", r->payload_hex, sizeof(r->payload_hex));
        json_extract_str(obj, "payload_dec", r->payload_dec, sizeof(r->payload_dec));
        if ((r->payload_hex[0] == '\0') || (r->payload_dec[0] == '\0')) {
            sensor_sample_t tmp;
            memset(&tmp, 0, sizeof(tmp));
            tmp.aht_temp    = r->aht_temp;
            tmp.aht_hum     = r->aht_hum;
            tmp.bmp_press   = r->bmp_press;
            tmp.bmp_temp    = r->bmp_temp;
            tmp.sensor_mask = r->sensor_mask;
            tmp.aht_ok      = r->aht_ok;
            tmp.bmp_ok      = r->bmp_ok;
            proto_build_ble_payload_from_sample(&tmp);
            if (r->payload_hex[0] == '\0') {
                snprintf(r->payload_hex, sizeof(r->payload_hex), "%s", tmp.payload_hex);
            }
            if (r->payload_dec[0] == '\0') {
                snprintf(r->payload_dec, sizeof(r->payload_dec), "%s", tmp.payload_dec);
            }
        }
        r->synced = true;

        out->count++;
        p = cb + 1;
    }

    db_compute_summary(out->rows, out->count, &out->summary);
    http_result_free(&res);
    return true;
}

/* -------------------------------------------------------------------------- */
/* Kiểm tra nhất quán dữ liệu giữa Local SQLite và Cloud Server               */
/* -------------------------------------------------------------------------- */
bool cloud_check_consistency(const cloud_config_t *cfg, cloud_consistency_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!cfg || (cfg->base_url[0] == '\0')) {
        snprintf(out->message, sizeof(out->message), "Chua cau hinh Cloud URL.");
        return false;
    }

    db_overview_t ov;
    db_get_overview(cfg->device_id[0] ? cfg->device_id : NULL, &ov);
    out->local_total   = ov.total_readings;
    out->local_synced  = ov.synced_readings;
    out->local_pending = ov.pending_readings;

    char query[256];
    if (cfg->device_id[0] != '\0') {
        char dev_enc[64];
        url_encode(cfg->device_id, dev_enc, sizeof(dev_enc));
        snprintf(query, sizeof(query),
                 "/rest/v1/sensor_readings?select=id&device_id=eq.%s&limit=1", dev_enc);
    } else {
        snprintf(query, sizeof(query), "/rest/v1/sensor_readings?select=id&limit=1");
    }

    http_result_t res;
    bool ok = winhttp_request(cfg, L"GET", query, "count=exact", NULL, &res);
    if (!ok || ((res.status_code != 200) && (res.status_code != 206))) {
        snprintf(out->message, sizeof(out->message),
                 ok ? "Khong doc duoc tong ban ghi Cloud (HTTP %lu)."
                    : "Mat mang: khong the doi chieu voi Cloud Server.",
                 (unsigned long)res.status_code);
        http_result_free(&res);
        return false;
    }

    /* Parse Content-Range: "0-0/123" hoặc "* /0" */
    int cloud_cnt = -1;
    char *slash = strchr(res.content_range, '/');
    if (slash != NULL) {
        cloud_cnt = atoi(slash + 1);
    }
    http_result_free(&res);

    if (cloud_cnt < 0) {
        snprintf(out->message, sizeof(out->message), "Cloud khong tra ve header Content-Range.");
        return false;
    }

    out->ok          = true;
    out->cloud_total = cloud_cnt;
    out->consistent  = (out->local_pending == 0) && (out->cloud_total >= out->local_synced);

    if (out->consistent) {
        snprintf(out->message, sizeof(out->message),
                 "NHAT QUAN 100%%! Local=%d (Pending=0) | Cloud=%d ban ghi (Device: %s)",
                 out->local_total, out->cloud_total, cfg->device_id);
    } else if (out->local_pending > 0) {
        snprintf(out->message, sizeof(out->message),
                 "DANG CHO DONG BO: Local=%d (Da day=%d, Cho day=%d) | Cloud=%d",
                 out->local_total, out->local_synced, out->local_pending, out->cloud_total);
    } else {
        snprintf(out->message, sizeof(out->message),
                 "CANH BAO LECH DU LIEU: Local=%d (Da day=%d) nhung Cloud chi co %d!",
                 out->local_total, out->local_synced, out->cloud_total);
    }
    return true;
}
