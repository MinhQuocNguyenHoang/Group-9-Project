/***************************************************************************//**
 * @file mesh_pc_app.c
 * @brief Windows C Application for BLE Mesh Câu 3:
 *        - 2-way UART VCOM communication with btmesh_server (115200 8N1)
 *        - Framed XOR checksum verification ($<BODY>*<XX>\r\n)
 *        - Local CSV database logging (mesh_sensor_data.csv, mesh_eval_report.csv)
 *        - Cloud Upload to Supabase REST API over HTTPS (WinHTTP)
 *        - Interactive remote configuration & Security/Performance evaluation
 *
 * Build (MinGW-w64 GCC):
 *   gcc -O2 -Wall -Wextra mesh_pc_app.c -o mesh_pc_app.exe -lwinhttp
 ******************************************************************************/
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>

/* ============================================================================
 * Cloud Configuration (loaded from cloud_config.ini)
 * ============================================================================ */
typedef struct {
  int  enabled;
  char base_url[256];
  char api_key[256];
  char device_id[64];
} cloud_cfg_t;

static cloud_cfg_t s_cloud = { 0, "", "", "Cau3_BLEMesh" };
static HANDLE      s_hCom  = INVALID_HANDLE_VALUE;
static volatile LONG s_running = 1;
static CRITICAL_SECTION s_lock;

/* ============================================================================
 * Live Evaluation Summary Cache
 * ============================================================================ */
typedef struct {
  char     src_addr[16];
  unsigned int tx_total;
  unsigned int ack_rx;
  unsigned int delay_last_ms;
  unsigned int delay_avg_ms;
  unsigned int delay_max_ms;
  double   avg_power_mw;
  unsigned int energy_per_pkt_uj;
  unsigned int total_energy_mj;
  unsigned int enc_us;
  unsigned int dec_us;
  unsigned long rx_ok;
  unsigned long lost;
  double   plr_pct;
  unsigned long sec_ok;
  unsigned long auth_fail;
  unsigned long replay_drop;
  double   comp_save_pct;
  bool     has_eval;
} eval_summary_t;

static eval_summary_t s_eval;

/* ============================================================================
 * Utilities: Timestamp, Checksum & Config
 * ============================================================================ */
static void get_iso_time(char *buf, size_t sz)
{
  time_t now = time(NULL);
  struct tm *t = localtime(&now);
  strftime(buf, sz, "%Y-%m-%d %H:%M:%S", t);
}

static uint8_t calc_xor_checksum(const char *body)
{
  uint8_t cs = 0;
  for (size_t i = 0; body[i] != '\0'; i++) {
    cs ^= (uint8_t)body[i];
  }
  return cs;
}

static bool verify_framed_line(char *line, char **body_out)
{
  if (!line || line[0] != '$') return false;
  char *star = strrchr(line + 1, '*');
  if (!star || strlen(star + 1) < 2) return false;

  unsigned int rx_cs = 0;
  if (sscanf(star + 1, "%2x", &rx_cs) != 1) return false;
  *star = '\0';

  if (calc_xor_checksum(line + 1) != (uint8_t)rx_cs) {
    return false;
  }
  *body_out = line + 1;
  return true;
}

static void load_cloud_config(const char *path)
{
  FILE *f = fopen(path, "r");
  if (!f) return;
  char line[512];
  while (fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = '\0';
    if (strncmp(line, "enabled=", 8) == 0) {
      s_cloud.enabled = atoi(line + 8);
    } else if (strncmp(line, "base_url=", 9) == 0) {
      strncpy(s_cloud.base_url, line + 9, sizeof(s_cloud.base_url) - 1);
    } else if (strncmp(line, "api_key=", 8) == 0) {
      strncpy(s_cloud.api_key, line + 8, sizeof(s_cloud.api_key) - 1);
    } else if (strncmp(line, "device_id=", 10) == 0) {
      strncpy(s_cloud.device_id, line + 10, sizeof(s_cloud.device_id) - 1);
    }
  }
  fclose(f);
}

/* ============================================================================
 * Cloud Upload (Supabase PostgREST HTTPS via WinHTTP)
 * ============================================================================ */
static bool cloud_post_json(const char *table_name, const char *json_body)
{
  if (!s_cloud.enabled || s_cloud.base_url[0] == '\0' || s_cloud.api_key[0] == '\0') {
    return false;
  }

  // Parse host from https://xxxx.supabase.co
  const char *host_start = strstr(s_cloud.base_url, "://");
  host_start = host_start ? (host_start + 3) : s_cloud.base_url;
  char host_utf8[128] = { 0 };
  size_t hlen = strcspn(host_start, "/:");
  if (hlen == 0 || hlen >= sizeof(host_utf8)) return false;
  memcpy(host_utf8, host_start, hlen);

  wchar_t w_host[128];
  wchar_t w_path[160];
  wchar_t w_headers[640];
  MultiByteToWideChar(CP_UTF8, 0, host_utf8, -1, w_host, 128);

  char path_utf8[160];
  snprintf(path_utf8, sizeof(path_utf8), "/rest/v1/%s", table_name);
  MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, w_path, 160);

  char hdr_utf8[640];
  snprintf(hdr_utf8, sizeof(hdr_utf8),
           "Content-Type: application/json\r\n"
           "apikey: %s\r\n"
           "Authorization: Bearer %s\r\n"
           "Prefer: return=minimal\r\n",
           s_cloud.api_key, s_cloud.api_key);
  MultiByteToWideChar(CP_UTF8, 0, hdr_utf8, -1, w_headers, 640);

  bool ok = false;
  HINTERNET hSession = WinHttpOpen(L"Cau3-BLEMesh/1.0",
                                   WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                   WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
  if (hSession) {
    WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 3000);
    HINTERNET hConn = WinHttpConnect(hSession, w_host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (hConn) {
      HINTERNET hReq = WinHttpOpenRequest(hConn, L"POST", w_path, NULL,
                                          WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES,
                                          WINHTTP_FLAG_SECURE);
      if (hReq) {
        if (WinHttpSendRequest(hReq, w_headers, (DWORD)-1,
                               (LPVOID)json_body, (DWORD)strlen(json_body),
                               (DWORD)strlen(json_body), 0)
            && WinHttpReceiveResponse(hReq, NULL)) {
          DWORD status = 0, sz = sizeof(status);
          WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              NULL, &status, &sz, NULL);
          ok = (status >= 200 && status < 300);
        }
        WinHttpCloseHandle(hReq);
      }
      WinHttpCloseHandle(hConn);
    }
    WinHttpCloseHandle(hSession);
  }
  return ok;
}

/* ============================================================================
 * Local CSV Database Writers
 * ============================================================================ */
static void init_csv_files(void)
{
  FILE *f = fopen("mesh_sensor_data.csv", "r");
  if (!f) {
    f = fopen("mesh_sensor_data.csv", "w");
    if (f) {
      fprintf(f, "timestamp,src_addr,seq,temp_c,hum_pct,valid,alert,filter,comp,is_delta,sec,wire_bytes,raw_bytes,segments,relayed,dec_us,rx_ok,lost,plr_pct\n");
      fclose(f);
    }
  } else {
    fclose(f);
  }

  f = fopen("mesh_eval_report.csv", "r");
  if (!f) {
    f = fopen("mesh_eval_report.csv", "w");
    if (f) {
      fprintf(f, "timestamp,src_addr,tx_total,ack_rx,delay_last_ms,delay_avg_ms,delay_max_ms,avg_power_mw,energy_per_pkt_uj,total_energy_mj,enc_us,dec_us,rx_ok,lost,plr_pct,sec_ok,auth_fail,replay_drop,comp_save_pct\n");
      fclose(f);
    }
  } else {
    fclose(f);
  }
}

static const char *filter_str(int f)
{
  switch (f) {
    case 0: return "RAW";
    case 1: return "MovAvg";
    case 2: return "EMA";
    case 3: return "Median";
    default: return "?";
  }
}

static const char *comp_str(int c)
{
  switch (c) {
    case 0: return "NONE";
    case 1: return "BITPACK";
    case 2: return "DELTA";
    default: return "?";
  }
}

/* ============================================================================
 * Telemetry Frame Processors
 * ============================================================================ */
static bool process_telemetry_body(const char *body, bool allow_cloud)
{
  char ts[32];
  get_iso_time(ts, sizeof(ts));

  if (strncmp(body, "MESH_DATA,", 10) == 0) {
    char src[16] = { 0 };
    unsigned int seq = 0, valid = 0, alert = 0, filt = 0, comp = 0, is_delta = 0;
    unsigned int sec = 0, wlen = 0, rlen = 0, seg = 0, relayed = 0, dec_us = 0;
    unsigned long rx_ok = 0, lost = 0;
    double temp = 0.0, hum = 0.0, plr = 0.0;

    int n = sscanf(body + 10,
                   "%15[^,],%u,%lf,%lf,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%lu,%lu,%lf",
                   src, &seq, &temp, &hum, &valid, &alert, &filt, &comp, &is_delta,
                   &sec, &wlen, &rlen, &seg, &relayed, &dec_us, &rx_ok, &lost, &plr);
    if (n < 18) return false;

    double save_pct = (rlen > 0) ? (((double)(rlen - wlen) * 100.0) / (double)rlen) : 0.0;

    EnterCriticalSection(&s_lock);
    printf("[%s] DATA src=0x%s #%u | T=%.2fC H=%.2f%% (%s%s) | %s/%s %s | %uB/%uB (-%.1f%%, %useg) | %s | dec=%uus | PLR=%.2f%%\n",
           ts, src, seq, temp, hum,
           valid ? "OK" : "NO_AHT20",
           alert ? " !ALERT!" : "",
           filter_str((int)filt),
           comp_str((int)comp),
           sec ? "AES-CCM" : "PLAIN",
           wlen, rlen, save_pct, seg,
           relayed ? "RELAYED" : "DIRECT",
           dec_us, plr);
    fflush(stdout);

    FILE *f = fopen("mesh_sensor_data.csv", "a");
    if (f) {
      fprintf(f, "%s,0x%s,%u,%.2f,%.2f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%lu,%lu,%.2f\n",
              ts, src, seq, temp, hum, valid, alert, filt, comp, is_delta,
              sec, wlen, rlen, seg, relayed, dec_us, rx_ok, lost, plr);
      fclose(f);
    }
    LeaveCriticalSection(&s_lock);

    if (allow_cloud && s_cloud.enabled) {
      char json[512];
      snprintf(json, sizeof(json),
               "{\"device_id\":\"%s\",\"src_addr\":\"0x%s\",\"recorded_at\":\"%s\","
               "\"seq_num\":%u,\"temp_c\":%.2f,\"hum_pct\":%.2f,\"sensor_valid\":%u,"
               "\"temp_alert\":%u,\"filter_mode\":%u,\"comp_mode\":%u,\"sec_mode\":%u,"
               "\"wire_bytes\":%u,\"raw_bytes\":%u,\"segments\":%u,\"relayed\":%u,"
               "\"decrypt_us\":%u,\"plr_pct\":%.2f}",
               s_cloud.device_id, src, ts, seq, temp, hum, valid, alert,
               filt, comp, sec, wlen, rlen, seg, relayed, dec_us, plr);
      (void)cloud_post_json("mesh_sensor_readings", json);
    }
    return true;
  }

  if (strncmp(body, "MESH_EVAL,", 10) == 0) {
    eval_summary_t e;
    memset(&e, 0, sizeof(e));
    int n = sscanf(body + 10,
                   "%15[^,],%u,%u,%u,%u,%u,%lf,%u,%u,%u,%u,%lu,%lu,%lf,%lu,%lu,%lu,%lf",
                   e.src_addr, &e.tx_total, &e.ack_rx,
                   &e.delay_last_ms, &e.delay_avg_ms, &e.delay_max_ms,
                   &e.avg_power_mw, &e.energy_per_pkt_uj, &e.total_energy_mj,
                   &e.enc_us, &e.dec_us,
                   &e.rx_ok, &e.lost, &e.plr_pct,
                   &e.sec_ok, &e.auth_fail, &e.replay_drop, &e.comp_save_pct);
    if (n < 18) return false;
    e.has_eval = true;

    EnterCriticalSection(&s_lock);
    s_eval = e;
    printf("\n+================ [BLE-MESH CAU 3 EVALUATION: 0x%s] ================+\n", e.src_addr);
    printf("| 1. ENERGY   : Avg=%.1f mW | Per-Pkt=%u uJ | Total=%u mJ             |\n",
           e.avg_power_mw, e.energy_per_pkt_uj, e.total_energy_mj);
    printf("| 2. LOSS PLR : RX=%lu | Lost=%lu | PLR=%.2f%% | CompSave=%.1f%%      |\n",
           e.rx_ok, e.lost, e.plr_pct, e.comp_save_pct);
    printf("| 3. DELAY    : Last=%u ms | Avg=%u ms | Max=%u ms (ACK=%u/%u)       |\n",
           e.delay_last_ms, e.delay_avg_ms, e.delay_max_ms, e.ack_rx, e.tx_total);
    printf("| 4. SECURITY : Verified=%lu | TamperBlk=%lu | ReplayBlk=%lu | %u/%uus |\n",
           e.sec_ok, e.auth_fail, e.replay_drop, e.enc_us, e.dec_us);
    printf("+======================================================================+\n\n");
    fflush(stdout);

    FILE *f = fopen("mesh_eval_report.csv", "a");
    if (f) {
      fprintf(f, "%s,0x%s,%u,%u,%u,%u,%u,%.1f,%u,%u,%u,%u,%lu,%lu,%.2f,%lu,%lu,%lu,%.2f\n",
              ts, e.src_addr, e.tx_total, e.ack_rx,
              e.delay_last_ms, e.delay_avg_ms, e.delay_max_ms,
              e.avg_power_mw, e.energy_per_pkt_uj, e.total_energy_mj,
              e.enc_us, e.dec_us, e.rx_ok, e.lost, e.plr_pct,
              e.sec_ok, e.auth_fail, e.replay_drop, e.comp_save_pct);
      fclose(f);
    }
    LeaveCriticalSection(&s_lock);

    if (allow_cloud && s_cloud.enabled) {
      char json[512];
      snprintf(json, sizeof(json),
               "{\"device_id\":\"%s\",\"src_addr\":\"0x%s\",\"recorded_at\":\"%s\","
               "\"avg_power_mw\":%.1f,\"energy_per_pkt_uj\":%u,\"total_energy_mj\":%u,"
               "\"delay_avg_ms\":%u,\"delay_max_ms\":%u,\"plr_pct\":%.2f,"
               "\"comp_save_pct\":%.2f,\"sec_ok\":%lu,\"auth_fail\":%lu,\"replay_drop\":%lu}",
               s_cloud.device_id, e.src_addr, ts,
               e.avg_power_mw, e.energy_per_pkt_uj, e.total_energy_mj,
               e.delay_avg_ms, e.delay_max_ms, e.plr_pct,
               e.comp_save_pct, e.sec_ok, e.auth_fail, e.replay_drop);
      (void)cloud_post_json("mesh_eval_logs", json);
    }
    return true;
  }

  if (strncmp(body, "MESH_SEC,", 9) == 0) {
    char evt[32] = { 0 }, src[16] = { 0 };
    unsigned int seq = 0;
    unsigned long auth_fail = 0, replay_drop = 0;
    sscanf(body + 9, "%31[^,],%15[^,],%u,%lu,%lu",
           evt, src, &seq, &auth_fail, &replay_drop);

    EnterCriticalSection(&s_lock);
    printf("\n*** [%s] SECURITY ALERT: %s | src=0x%s seq=%u | Total Blocked: Auth=%lu, Replay=%lu ***\n\n",
           ts, evt, src, seq, auth_fail, replay_drop);
    fflush(stdout);

    FILE *f = fopen("mesh_security_events.log", "a");
    if (f) {
      fprintf(f, "[%s] %s src=0x%s seq=%u auth_fail=%lu replay_drop=%lu\n",
              ts, evt, src, seq, auth_fail, replay_drop);
      fclose(f);
    }
    LeaveCriticalSection(&s_lock);
    return true;
  }

  if (strncmp(body, "ACK,", 4) == 0 || strncmp(body, "PONG,", 5) == 0 || strncmp(body, "ERR,", 4) == 0) {
    EnterCriticalSection(&s_lock);
    printf("[%s] SERVER -> %s\n", ts, body);
    fflush(stdout);
    LeaveCriticalSection(&s_lock);
    return true;
  }
  return false;
}

/* ============================================================================
 * UART Serial Port Helpers
 * ============================================================================ */
static bool open_serial_port(const char *com_name)
{
  char full_path[64];
  snprintf(full_path, sizeof(full_path), "\\\\.\\%s", com_name);

  s_hCom = CreateFileA(full_path, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                       OPEN_EXISTING, 0, NULL);
  if (s_hCom == INVALID_HANDLE_VALUE) {
    return false;
  }

  DCB dcb = { 0 };
  dcb.DCBlength = sizeof(dcb);
  GetCommState(s_hCom, &dcb);
  dcb.BaudRate = CBR_115200;
  dcb.ByteSize = 8;
  dcb.Parity   = NOPARITY;
  dcb.StopBits = ONESTOPBIT;
  dcb.fOutxCtsFlow = FALSE;
  dcb.fRtsControl  = RTS_CONTROL_DISABLE;
  SetCommState(s_hCom, &dcb);

  COMMTIMEOUTS to = { 0 };
  to.ReadIntervalTimeout         = 20;
  to.ReadTotalTimeoutConstant    = 50;
  to.ReadTotalTimeoutMultiplier  = 0;
  to.WriteTotalTimeoutConstant   = 200;
  SetCommTimeouts(s_hCom, &to);

  PurgeComm(s_hCom, PURGE_RXCLEAR | PURGE_TXCLEAR);
  return true;
}

static void send_uart_cmd(const char *cmd)
{
  if (s_hCom == INVALID_HANDLE_VALUE) return;
  char frame[200];
  uint8_t cs = calc_xor_checksum(cmd);
  int len = snprintf(frame, sizeof(frame), "$%s*%02X\r\n", cmd, (unsigned int)cs);
  DWORD written = 0;
  WriteFile(s_hCom, frame, (DWORD)len, &written, NULL);
}

static DWORD WINAPI uart_rx_thread(LPVOID param)
{
  (void)param;
  char line[512];
  size_t pos = 0;
  char rx_chunk[128];

  while (InterlockedCompareExchange(&s_running, 1, 1) == 1) {
    DWORD nread = 0;
    if (ReadFile(s_hCom, rx_chunk, sizeof(rx_chunk), &nread, NULL) && nread > 0) {
      for (DWORD i = 0; i < nread; i++) {
        char c = rx_chunk[i];
        if (c == '\n' || c == '\r') {
          if (pos > 0) {
            line[pos] = '\0';
            char *body = NULL;
            if (verify_framed_line(line, &body)) {
              (void)process_telemetry_body(body, true);
            } else if (line[0] == '[') {
              EnterCriticalSection(&s_lock);
              printf("  (log) %s\n", line);
              fflush(stdout);
              LeaveCriticalSection(&s_lock);
            }
            pos = 0;
          }
        } else if (pos < sizeof(line) - 1) {
          line[pos++] = c;
        } else {
          pos = 0;
        }
      }
    }
  }
  return 0;
}

/* ============================================================================
 * Self-Test Mode (runs offline without hardware)
 * ============================================================================ */
static int run_selftest(void)
{
  printf("[SELFTEST] Running PC App protocol + CSV verification...\n");
  init_csv_files();

  const char *raw_data = "MESH_DATA,0002,15,28.50,65.20,1,0,1,2,1,1,8,19,1,1,42,15,0,0.00";
  char framed[256];
  snprintf(framed, sizeof(framed), "$%s*%02X", raw_data, calc_xor_checksum(raw_data));

  char *body = NULL;
  if (!verify_framed_line(framed, &body) || !process_telemetry_body(body, false)) {
    printf("[SELFTEST] FAIL: MESH_DATA parse failed!\n");
    return 1;
  }

  const char *raw_eval = "MESH_EVAL,0002,15,15,24,26,38,25.4,1142,381,45,42,15,0,0.00,15,1,1,57.89";
  snprintf(framed, sizeof(framed), "$%s*%02X", raw_eval, calc_xor_checksum(raw_eval));
  if (!verify_framed_line(framed, &body) || !process_telemetry_body(body, false)) {
    printf("[SELFTEST] FAIL: MESH_EVAL parse failed!\n");
    return 1;
  }

  const char *raw_sec = "MESH_SEC,AUTH_FAIL,0002,16,1,0";
  snprintf(framed, sizeof(framed), "$%s*%02X", raw_sec, calc_xor_checksum(raw_sec));
  if (!verify_framed_line(framed, &body) || !process_telemetry_body(body, false)) {
    printf("[SELFTEST] FAIL: MESH_SEC parse failed!\n");
    return 1;
  }

  // Bad checksum must be rejected
  strcpy(framed, "$MESH_SEC,AUTH_FAIL,0002,16,1,0*00");
  if (verify_framed_line(framed, &body)) {
    printf("[SELFTEST] FAIL: Bad checksum was not rejected!\n");
    return 1;
  }

  printf("[SELFTEST] ALL 4 PC APP TESTS PASSED!\n");
  return 0;
}

/* ============================================================================
 * Main Entry
 * ============================================================================ */
static void print_help(void)
{
  printf("\n--- [Lenh dieu khien tu PC -> Server -> BLE Mesh Client] ---\n");
  printf("  SET:PERIOD=2000    : Chu ky lay mau AHT20 (500..60000 ms)\n");
  printf("  SET:FILTER=1       : Bo loc DSP (0=RAW, 1=MovAvg, 2=EMA, 3=Median)\n");
  printf("  SET:COMPRESS=2     : Nen du lieu (0=NONE 19B, 1=BITPACK 10B, 2=DELTA 8B)\n");
  printf("  SET:SECURITY=1     : Bao mat E2E (0=OFF, 1=AES-128-CCM)\n");
  printf("  SET:THRESH=35.0    : Nguong canh bao nhiet do (C)\n");
  printf("  GET:NOW            : Doc AHT20 ngay lap tuc\n");
  printf("  GET:EVAL           : Lay bang danh gia 4 tieu chi ngay\n");
  printf("  TEST:TAMPER        : Demo tan cong sua doi bit (kiem thu MIC AES-CCM)\n");
  printf("  TEST:REPLAY        : Demo tan cong phat lai goi tin cu (Anti-Replay)\n");
  printf("  TEST:BADKEY        : Demo tan cong sai khoa ma hoa (Wrong Key)\n");
  printf("  RESET:STATS        : Reset thong ke danh gia\n");
  printf("  PING               : Kiem tra ket noi UART voi Server\n");
  printf("  HELP / QUIT        : Hien menu / Thoat\n");
  printf("------------------------------------------------------------\n\n");
}

int main(int argc, char **argv)
{
  InitializeCriticalSection(&s_lock);

  if (argc >= 2 && strcmp(argv[1], "--selftest") == 0) {
    int rc = run_selftest();
    DeleteCriticalSection(&s_lock);
    return rc;
  }

  load_cloud_config("cloud_config.ini");
  init_csv_files();

  char com_port[32] = { 0 };
  if (argc >= 2) {
    strncpy(com_port, argv[1], sizeof(com_port) - 1);
  } else {
    printf("============================================================\n");
    printf(" BLE-MESH CAU 3 | PC UART GATEWAY + DATABASE + CLOUD UPLOAD\n");
    printf("============================================================\n");
    printf("Nhap cong COM cua btmesh_server (vi du COM5): ");
    if (!fgets(com_port, sizeof(com_port), stdin)) return 1;
    com_port[strcspn(com_port, "\r\n")] = '\0';
  }

  if (!open_serial_port(com_port)) {
    printf("[ERROR] Khong the mo cong %s (kiem tra Device Manager / COM port)\n", com_port);
    return 1;
  }

  printf("[OK] Da ket noi %s @ 115200 8N1 | Cloud=%s\n",
         com_port, s_cloud.enabled ? s_cloud.base_url : "OFF (Local CSV)");
  print_help();

  HANDLE hThread = CreateThread(NULL, 0, uart_rx_thread, NULL, 0, NULL);
  send_uart_cmd("PING");

  char cmd[128];
  while (fgets(cmd, sizeof(cmd), stdin)) {
    cmd[strcspn(cmd, "\r\n")] = '\0';
    if (cmd[0] == '\0') continue;
    if (_stricmp(cmd, "QUIT") == 0 || _stricmp(cmd, "EXIT") == 0) {
      break;
    } else if (_stricmp(cmd, "HELP") == 0) {
      print_help();
    } else {
      send_uart_cmd(cmd);
    }
  }

  InterlockedExchange(&s_running, 0);
  if (hThread) {
    WaitForSingleObject(hThread, 1000);
    CloseHandle(hThread);
  }
  CloseHandle(s_hCom);
  DeleteCriticalSection(&s_lock);
  return 0;
}
