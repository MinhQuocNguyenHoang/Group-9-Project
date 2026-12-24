#!/usr/bin/env python3
"""
Cross-platform Web GUI Dashboard for BLE-Mesh Cau 3 (Windows & Linux).
Uses pyserial instead of POSIX termios so it runs natively on Windows COMx
and Linux /dev/ttyACM* / /dev/ttyUSB*, and packages cleanly with PyInstaller.

Usage:
  python mesh_pc_gui_win.py [COM5] [--port 8765] [--no-browser]
  python mesh_pc_gui_win.py --demo [--port 8765]
"""

import argparse
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import math
import os
import sys
import threading
import time
import urllib.error
import urllib.request
import webbrowser

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    serial = None
    list_ports = None

SENSOR_CSV_HEADER = (
    "timestamp,src_addr,seq,temp_c,hum_pct,valid,alert,filter,comp,is_delta,"
    "sec,wire_bytes,raw_bytes,segments,relayed,dec_us,rx_ok,lost,plr_pct\n"
)
EVAL_CSV_HEADER = (
    "timestamp,src_addr,tx_total,ack_rx,delay_last_ms,delay_avg_ms,delay_max_ms,"
    "avg_power_mw,energy_per_pkt_uj,total_energy_mj,enc_us,dec_us,rx_ok,lost,"
    "plr_pct,sec_ok,auth_fail,replay_drop,comp_save_pct\n"
)

FILTER_NAMES = {0: "RAW", 1: "MovAvg", 2: "EMA", 3: "Median"}
COMP_NAMES = {0: "NONE", 1: "BITPACK", 2: "DELTA"}

io_lock = threading.Lock()


def get_base_dir() -> str:
    if getattr(sys, "frozen", False):
        return os.path.dirname(os.path.abspath(sys.executable))
    return os.path.dirname(os.path.abspath(__file__))


def now_iso() -> str:
    return time.strftime("%Y-%m-%d %H:%M:%S")


def calc_xor_checksum(body: str) -> int:
    cs = 0
    for b in body.encode("utf-8", errors="ignore"):
        cs ^= b
    return cs


def verify_framed_line(line: str):
    if not line.startswith("$"):
        return None
    star_idx = line.rfind("*")
    if star_idx <= 0 or len(line) - star_idx - 1 < 2:
        return None
    try:
        rx_cs = int(line[star_idx + 1 : star_idx + 3], 16)
    except ValueError:
        return None
    body = line[1:star_idx]
    if calc_xor_checksum(body) != rx_cs:
        return None
    return body


def load_cloud_config(path: str) -> dict:
    cfg = {
        "enabled": 0,
        "base_url": "",
        "api_key": "",
        "device_id": "Cau3_BLEMesh_Nhom9",
    }
    if not os.path.isfile(path):
        return cfg
    with open(path, "r", encoding="utf-8") as f:
        for raw in f:
            line = raw.strip()
            if line.startswith("enabled="):
                try:
                    cfg["enabled"] = int(line[8:])
                except ValueError:
                    pass
            elif line.startswith("base_url="):
                cfg["base_url"] = line[9:].strip()
            elif line.startswith("api_key="):
                cfg["api_key"] = line[8:].strip()
            elif line.startswith("device_id="):
                cfg["device_id"] = line[10:].strip()
    return cfg


def cloud_post_json(cloud: dict, table_name: str, payload: dict) -> bool:
    if not cloud["enabled"] or not cloud["base_url"] or not cloud["api_key"]:
        return False
    url = f"{cloud['base_url'].rstrip('/')}/rest/v1/{table_name}"
    data = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(
        url,
        data=data,
        method="POST",
        headers={
            "Content-Type": "application/json",
            "apikey": cloud["api_key"],
            "Authorization": f"Bearer {cloud['api_key']}",
            "Prefer": "return=minimal",
        },
    )
    try:
        with urllib.request.urlopen(req, timeout=3.0) as resp:
            return 200 <= resp.status < 300
    except (urllib.error.URLError, OSError):
        return False


def init_csv_files(base_dir: str):
    sensor_csv = os.path.join(base_dir, "mesh_sensor_data.csv")
    eval_csv = os.path.join(base_dir, "mesh_eval_report.csv")
    if not os.path.exists(sensor_csv):
        with open(sensor_csv, "w", encoding="utf-8") as f:
            f.write(SENSOR_CSV_HEADER)
    if not os.path.exists(eval_csv):
        with open(eval_csv, "w", encoding="utf-8") as f:
            f.write(EVAL_CSV_HEADER)


def process_telemetry_body(
    body: str, cloud: dict, base_dir: str, allow_cloud: bool, on_event=None
) -> bool:
    ts = now_iso()

    if body.startswith("MESH_DATA,"):
        parts = body[10:].split(",")
        if len(parts) < 18:
            return False
        try:
            src = parts[0]
            seq = int(parts[1])
            temp = float(parts[2])
            hum = float(parts[3])
            valid = int(parts[4])
            alert = int(parts[5])
            filt = int(parts[6])
            comp = int(parts[7])
            is_delta = int(parts[8])
            sec = int(parts[9])
            wlen = int(parts[10])
            rlen = int(parts[11])
            seg = int(parts[12])
            relayed = int(parts[13])
            dec_us = int(parts[14])
            rx_ok = int(parts[15])
            lost = int(parts[16])
            plr = float(parts[17])
        except ValueError:
            return False

        save_pct = ((rlen - wlen) * 100.0 / rlen) if rlen > 0 else 0.0
        with io_lock:
            print(
                f"[{ts}] DATA src=0x{src} #{seq} | "
                f"T={temp:.2f}C H={hum:.2f}% ({'OK' if valid else 'NO_AHT20'}"
                f"{' !ALERT!' if alert else ''}) | "
                f"{FILTER_NAMES.get(filt, '?')}/{COMP_NAMES.get(comp, '?')} "
                f"{'AES-CCM' if sec else 'PLAIN'} | "
                f"{wlen}B/{rlen}B (-{save_pct:.1f}%, {seg}seg) | "
                f"{'RELAYED' if relayed else 'DIRECT'} | dec={dec_us}us | PLR={plr:.2f}%",
                flush=True,
            )
            with open(os.path.join(base_dir, "mesh_sensor_data.csv"), "a", encoding="utf-8") as f:
                f.write(
                    f"{ts},0x{src},{seq},{temp:.2f},{hum:.2f},{valid},{alert},"
                    f"{filt},{comp},{is_delta},{sec},{wlen},{rlen},{seg},{relayed},"
                    f"{dec_us},{rx_ok},{lost},{plr:.2f}\n"
                )

        if allow_cloud and cloud["enabled"]:
            payload = {
                "device_id": cloud["device_id"],
                "src_addr": f"0x{src}",
                "recorded_at": ts,
                "seq_num": seq,
                "temp_c": round(temp, 2),
                "hum_pct": round(hum, 2),
                "sensor_valid": valid,
                "temp_alert": alert,
                "filter_mode": filt,
                "comp_mode": comp,
                "sec_mode": sec,
                "wire_bytes": wlen,
                "raw_bytes": rlen,
                "segments": seg,
                "relayed": relayed,
                "decrypt_us": dec_us,
                "plr_pct": round(plr, 2),
            }
            threading.Thread(
                target=cloud_post_json, args=(cloud, "mesh_sensor_readings", payload), daemon=True
            ).start()
        if on_event is not None:
            on_event(
                {
                    "type": "data",
                    "ts": ts,
                    "src": f"0x{src}",
                    "seq": seq,
                    "temp": round(temp, 2),
                    "hum": round(hum, 2),
                    "valid": valid,
                    "alert": alert,
                    "filter": FILTER_NAMES.get(filt, "?"),
                    "filter_id": filt,
                    "comp": COMP_NAMES.get(comp, "?"),
                    "comp_id": comp,
                    "is_delta": is_delta,
                    "sec": sec,
                    "wire_bytes": wlen,
                    "raw_bytes": rlen,
                    "save_pct": round(save_pct, 1),
                    "segments": seg,
                    "relayed": relayed,
                    "dec_us": dec_us,
                    "rx_ok": rx_ok,
                    "lost": lost,
                    "plr": round(plr, 2),
                }
            )
        return True

    if body.startswith("MESH_EVAL,"):
        parts = body[10:].split(",")
        if len(parts) < 18:
            return False
        try:
            src_addr = parts[0]
            tx_total = int(parts[1])
            ack_rx = int(parts[2])
            delay_last = int(parts[3])
            delay_avg = int(parts[4])
            delay_max = int(parts[5])
            avg_power = float(parts[6])
            energy_per_pkt = int(parts[7])
            total_energy = int(parts[8])
            enc_us = int(parts[9])
            dec_us = int(parts[10])
            rx_ok = int(parts[11])
            lost = int(parts[12])
            plr_pct = float(parts[13])
            sec_ok = int(parts[14])
            auth_fail = int(parts[15])
            replay_drop = int(parts[16])
            comp_save_pct = float(parts[17])
        except ValueError:
            return False

        with io_lock:
            print(
                f"[{ts}] EVAL src=0x{src_addr} | Pwr={avg_power:.1f}mW E={energy_per_pkt}uJ/p | "
                f"DelayAvg={delay_avg}ms | PLR={plr_pct:.2f}% | Save={comp_save_pct:.1f}%",
                flush=True,
            )
            with open(os.path.join(base_dir, "mesh_eval_report.csv"), "a", encoding="utf-8") as f:
                f.write(
                    f"{ts},0x{src_addr},{tx_total},{ack_rx},{delay_last},{delay_avg},{delay_max},"
                    f"{avg_power:.1f},{energy_per_pkt},{total_energy},{enc_us},{dec_us},"
                    f"{rx_ok},{lost},{plr_pct:.2f},{sec_ok},{auth_fail},{replay_drop},{comp_save_pct:.2f}\n"
                )

        if allow_cloud and cloud["enabled"]:
            payload = {
                "device_id": cloud["device_id"],
                "src_addr": f"0x{src_addr}",
                "recorded_at": ts,
                "avg_power_mw": round(avg_power, 1),
                "energy_per_pkt_uj": energy_per_pkt,
                "total_energy_mj": total_energy,
                "delay_avg_ms": delay_avg,
                "delay_max_ms": delay_max,
                "plr_pct": round(plr_pct, 2),
                "comp_save_pct": round(comp_save_pct, 2),
                "sec_ok": sec_ok,
                "auth_fail": auth_fail,
                "replay_drop": replay_drop,
            }
            threading.Thread(
                target=cloud_post_json, args=(cloud, "mesh_eval_logs", payload), daemon=True
            ).start()
        if on_event is not None:
            on_event(
                {
                    "type": "eval",
                    "ts": ts,
                    "src": f"0x{src_addr}",
                    "tx_total": tx_total,
                    "ack_rx": ack_rx,
                    "delay_last_ms": delay_last,
                    "delay_avg_ms": delay_avg,
                    "delay_max_ms": delay_max,
                    "avg_power_mw": round(avg_power, 1),
                    "energy_per_pkt_uj": energy_per_pkt,
                    "total_energy_mj": total_energy,
                    "enc_us": enc_us,
                    "dec_us": dec_us,
                    "rx_ok": rx_ok,
                    "lost": lost,
                    "plr_pct": round(plr_pct, 2),
                    "sec_ok": sec_ok,
                    "auth_fail": auth_fail,
                    "replay_drop": replay_drop,
                    "comp_save_pct": round(comp_save_pct, 2),
                }
            )
        return True

    if body.startswith("MESH_SEC,"):
        parts = body[9:].split(",")
        if len(parts) < 5:
            return False
        evt, src = parts[0], parts[1]
        seq = int(parts[2])
        auth_fail = int(parts[3])
        replay_drop = int(parts[4])

        with io_lock:
            print(
                f"[{ts}] SECURITY ALERT: {evt} | src=0x{src} seq={seq} | "
                f"Auth={auth_fail}, Replay={replay_drop}",
                flush=True,
            )
            with open(os.path.join(base_dir, "mesh_security_events.log"), "a", encoding="utf-8") as f:
                f.write(f"[{ts}] {evt} src=0x{src} seq={seq} auth_fail={auth_fail} replay_drop={replay_drop}\n")
        if on_event is not None:
            on_event(
                {
                    "type": "sec",
                    "ts": ts,
                    "evt": evt,
                    "src": f"0x{src}",
                    "seq": seq,
                    "auth_fail": auth_fail,
                    "replay_drop": replay_drop,
                }
            )
        return True

    if body.startswith(("ACK,", "PONG,", "ERR,")):
        with io_lock:
            print(f"[{ts}] SERVER -> {body}", flush=True)
        if on_event is not None:
            on_event({"type": "reply", "ts": ts, "msg": body})
        return True

    return False


HTML_PAGE = r"""<!doctype html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>BLE-Mesh Cau 3 | Control & Monitor GUI</title>
<style>
  :root {
    --bg: #0f172a; --card: #1e293b; --border: #334155; --text: #e2e8f0;
    --muted: #94a3b8; --accent: #38bdf8; --ok: #22c55e; --warn: #f59e0b; --err: #ef4444;
  }
  * { box-sizing: border-box; }
  body { margin: 0; font-family: system-ui, -apple-system, sans-serif; background: var(--bg); color: var(--text); }
  header {
    display: flex; justify-content: space-between; align-items: center; padding: 14px 22px;
    background: #0b1220; border-bottom: 1px solid var(--border);
  }
  header h1 { margin: 0; font-size: 18px; letter-spacing: .3px; }
  .pill { padding: 4px 10px; border-radius: 999px; font-size: 12px; font-weight: 600; background: #1e293b; border: 1px solid var(--border); }
  .pill.ok { color: var(--ok); border-color: rgba(34,197,94,.4); }
  .pill.alert { color: var(--err); border-color: rgba(239,68,68,.6); background: rgba(239,68,68,.12); }
  .wrap { max-width: 1260px; margin: 18px auto; padding: 0 16px; display: grid; gap: 16px; }
  .grid4 { display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 14px; }
  .grid2 { display: grid; grid-template-columns: 1.2fr 1fr; gap: 16px; }
  @media (max-width: 920px) { .grid2 { grid-template-columns: 1fr; } }
  .card { background: var(--card); border: 1px solid var(--border); border-radius: 12px; padding: 16px; }
  .card h2 { margin: 0 0 12px; font-size: 14px; color: var(--muted); text-transform: uppercase; letter-spacing: .6px; }
  .big { font-size: 32px; font-weight: 700; line-height: 1.1; }
  .sub { margin-top: 6px; font-size: 13px; color: var(--muted); }
  .row { display: flex; gap: 10px; align-items: center; flex-wrap: wrap; margin-bottom: 10px; }
  label { font-size: 13px; color: var(--muted); min-width: 120px; }
  input, select {
    background: #0f172a; color: var(--text); border: 1px solid var(--border); border-radius: 8px;
    padding: 7px 10px; font-size: 13px;
  }
  button {
    background: #0284c7; color: #fff; border: none; border-radius: 8px; padding: 8px 13px;
    font-size: 13px; font-weight: 600; cursor: pointer;
  }
  button:hover { filter: brightness(1.1); }
  button.sec { background: #334155; }
  button.warn { background: #d97706; }
  button.danger { background: #dc2626; }
  .eval-grid { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
  .eval-box { background: #0f172a; border: 1px solid var(--border); border-radius: 8px; padding: 10px 12px; }
  .eval-box .k { font-size: 11px; color: var(--muted); text-transform: uppercase; }
  .eval-box .v { font-size: 16px; font-weight: 700; margin-top: 4px; }
  #logbox {
    background: #090e1a; border: 1px solid var(--border); border-radius: 8px; padding: 10px;
    height: 240px; overflow-y: auto; font-family: ui-monospace, monospace; font-size: 12px; line-height: 1.5;
  }
  .log-sec { color: #f87171; font-weight: 600; }
  .log-reply { color: #38bdf8; }
  .log-eval { color: #a78bfa; }
  svg { width: 100%; height: 170px; background: #0b1220; border-radius: 8px; border: 1px solid var(--border); }
</style>
</head>
<body>
<header>
  <h1>BLE-Mesh Cau 3 | Server Gateway GUI</h1>
  <div style="display:flex;gap:10px;align-items:center">
    <span id="portPill" class="pill">--</span>
    <span id="cloudPill" class="pill">--</span>
    <span id="alertPill" class="pill ok">STATUS: OK</span>
  </div>
</header>

<div class="wrap">
  <div class="grid4">
    <div class="card">
      <h2>Nhiet Do (AHT20)</h2>
      <div class="big" id="tempVal">--.- &deg;C</div>
      <div class="sub" id="tempSub">Chua co du lieu</div>
    </div>
    <div class="card">
      <h2>Do Am (AHT20)</h2>
      <div class="big" id="humVal">--.- %</div>
      <div class="sub" id="humSub">Seq: --</div>
    </div>
    <div class="card">
      <h2>Che Do &amp; Nen</h2>
      <div class="big" style="font-size:22px" id="modeVal">-- / --</div>
      <div class="sub" id="bytesVal">Wire: --B / Raw: --B</div>
    </div>
    <div class="card">
      <h2>Bao Mat &amp; PLR</h2>
      <div class="big" style="font-size:22px" id="secVal">--</div>
      <div class="sub" id="plrVal">PLR: --% | Dec: -- us</div>
    </div>
  </div>

  <div class="grid2">
    <div class="card">
      <h2>Dieu Khien Tu Xa (PC &rarr; Server &rarr; Client)</h2>
      <div class="row">
        <label>Chu ky (ms)</label>
        <input id="periodIn" type="number" min="500" max="60000" step="100" value="2000" style="width:110px">
        <button onclick="sendCmd('SET:PERIOD=' + val('periodIn'))">Ap dung</button>
      </div>
      <div class="row">
        <label>Bo loc DSP</label>
        <select id="filterIn">
          <option value="0">0 - RAW</option>
          <option value="1" selected>1 - Moving Avg (5)</option>
          <option value="2">2 - EMA (0.3)</option>
          <option value="3">3 - Median (3)</option>
        </select>
        <button onclick="sendCmd('SET:FILTER=' + val('filterIn'))">Doi Filter</button>
      </div>
      <div class="row">
        <label>Nen du lieu</label>
        <select id="compIn">
          <option value="0">0 - NONE (19B)</option>
          <option value="1">1 - BITPACK (10B)</option>
          <option value="2" selected>2 - DELTA (8B, 1 seg)</option>
        </select>
        <button onclick="sendCmd('SET:COMPRESS=' + val('compIn'))">Doi Nen</button>
      </div>
      <div class="row">
        <label>Bao mat E2E</label>
        <select id="secIn">
          <option value="1" selected>1 - AES-128-CCM + Anti-Replay</option>
          <option value="0">0 - OFF (Plaintext Layer-1)</option>
        </select>
        <button onclick="sendCmd('SET:SECURITY=' + val('secIn'))">Doi Bao Mat</button>
      </div>
      <div class="row">
        <label>Nguong nhiet (&deg;C)</label>
        <input id="threshIn" type="number" min="-20" max="100" step="0.5" value="35.0" style="width:110px">
        <button onclick="sendCmd('SET:THRESH=' + val('threshIn'))">Dat nguong</button>
      </div>
      <div class="row" style="margin-top:12px">
        <button class="sec" onclick="sendCmd('PING')">PING Server</button>
        <button onclick="sendCmd('GET:NOW')">Doc Mau Ngay</button>
        <button onclick="sendCmd('GET:EVAL')">Lay Eval Ngay</button>
        <button class="sec" onclick="sendCmd('RESET:STATS')">Reset Stats</button>
      </div>
      <div class="row">
        <button class="danger" onclick="sendCmd('TEST:TAMPER')">Test Tamper (1-bit)</button>
        <button class="warn" onclick="sendCmd('TEST:REPLAY')">Test Replay</button>
        <button class="danger" onclick="sendCmd('TEST:BADKEY')">Test Wrong Key</button>
      </div>
    </div>

    <div class="card">
      <h2>Danh Gia 4 Tieu Chi (Client &harr; Server)</h2>
      <div class="eval-grid">
        <div class="eval-box">
          <div class="k">1. Energy</div>
          <div class="v" id="evEnergy">-- mW | -- uJ/p</div>
          <div class="sub" id="evTotalE">Total: -- mJ</div>
        </div>
        <div class="eval-box">
          <div class="k">2. Loss &amp; Compression</div>
          <div class="v" id="evPlr">PLR: --%</div>
          <div class="sub" id="evSave">RX/Lost: --/-- | Save: --%</div>
        </div>
        <div class="eval-box">
          <div class="k">3. Latency (RTT/2)</div>
          <div class="v" id="evDelay">Avg: -- ms</div>
          <div class="sub" id="evDelaySub">Last: -- | Max: -- | ACK: --/--</div>
        </div>
        <div class="eval-box">
          <div class="k">4. Security</div>
          <div class="v" id="evSec">OK: --</div>
          <div class="sub" id="evSecSub">TamperBlk: -- | ReplayBlk: --</div>
        </div>
      </div>
      <h2 style="margin-top:14px">Bieu Do Nhiet Do (&deg;C) &amp; Do Am (%)</h2>
      <svg id="chart" viewBox="0 0 600 170" preserveAspectRatio="none"></svg>
    </div>
  </div>

  <div class="card">
    <h2>Nhat Ky Su Kien &amp; Phan Hoi UART</h2>
    <div id="logbox"></div>
  </div>
</div>

<script>
const val = id => document.getElementById(id).value;
const esc = s => String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;');

async function sendCmd(cmd) {
  const res = await fetch('/api/cmd', {
    method: 'POST',
    headers: {'Content-Type': 'application/json'},
    body: JSON.stringify({cmd})
  });
  const j = await res.json();
  if (!j.ok) alert(j.error || 'Gui lenh that bai');
}

function drawChart(history) {
  const svg = document.getElementById('chart');
  if (!history || history.length < 2) {
    svg.innerHTML = '<text x="16" y="90" fill="#64748b" font-size="13">Dang cho du lieu tu Client...</text>';
    return;
  }
  const w = 600, h = 170, pad = 16;
  const temps = history.map(p => p.temp);
  const hums = history.map(p => p.hum);
  const tMin = Math.min(...temps) - 0.5, tMax = Math.max(...temps) + 0.5;
  const hMin = Math.min(...hums) - 2, hMax = Math.max(...hums) + 2;

  const mkPath = (arr, mn, mx) => arr.map((v, i) => {
    const x = pad + (i * (w - 2 * pad)) / (arr.length - 1);
    const y = h - pad - ((v - mn) / Math.max(mx - mn, 0.01)) * (h - 2 * pad);
    return (i === 0 ? 'M' : 'L') + x.toFixed(1) + ' ' + y.toFixed(1);
  }).join(' ');

  svg.innerHTML = `
    <path d="${mkPath(temps, tMin, tMax)}" fill="none" stroke="#38bdf8" stroke-width="2.2"/>
    <path d="${mkPath(hums, hMin, hMax)}" fill="none" stroke="#22c55e" stroke-width="2"/>
    <text x="12" y="18" fill="#38bdf8" font-size="11">Temp (${tMin.toFixed(1)}..${tMax.toFixed(1)} C)</text>
    <text x="190" y="18" fill="#22c55e" font-size="11">Hum (${hMin.toFixed(0)}..${hMax.toFixed(0)} %)</text>
  `;
}

async function refresh() {
  try {
    const r = await fetch('/api/state');
    const s = await r.json();
    document.getElementById('portPill').textContent = s.port + ' @ 115200';
    document.getElementById('cloudPill').textContent = 'Cloud: ' + (s.cloud_enabled ? 'ON' : 'CSV Local');

    if (s.last_data) {
      const d = s.last_data;
      document.getElementById('tempVal').textContent = d.temp.toFixed(2) + ' °C';
      document.getElementById('tempSub').textContent = `Src ${d.src} | ${d.valid ? 'Sensor OK' : 'NO_AHT20'} | ${d.relayed ? 'RELAYED' : 'DIRECT'}`;
      document.getElementById('humVal').textContent = d.hum.toFixed(2) + ' %';
      document.getElementById('humSub').textContent = `Seq #${d.seq} | ${d.ts}`;
      document.getElementById('modeVal').textContent = `${d.filter} / ${d.comp}`;
      document.getElementById('bytesVal').textContent = `Wire: ${d.wire_bytes}B / Raw: ${d.raw_bytes}B (-${d.save_pct}%, ${d.segments} seg)`;
      document.getElementById('secVal').textContent = d.sec ? 'AES-128-CCM' : 'PLAIN (L1)';
      document.getElementById('plrVal').textContent = `PLR: ${d.plr}% | Dec: ${d.dec_us} us`;

      const ap = document.getElementById('alertPill');
      if (d.alert) {
        ap.textContent = 'TEMP ALERT!';
        ap.className = 'pill alert';
      } else {
        ap.textContent = 'STATUS: OK';
        ap.className = 'pill ok';
      }
    }

    if (s.last_eval) {
      const e = s.last_eval;
      document.getElementById('evEnergy').textContent = `${e.avg_power_mw} mW | ${e.energy_per_pkt_uj} uJ/p`;
      document.getElementById('evTotalE').textContent = `Total: ${e.total_energy_mj} mJ | Enc/Dec: ${e.enc_us}/${e.dec_us} us`;
      document.getElementById('evPlr').textContent = `PLR: ${e.plr_pct}%`;
      document.getElementById('evSave').textContent = `RX/Lost: ${e.rx_ok}/${e.lost} | Save: ${e.comp_save_pct}%`;
      document.getElementById('evDelay').textContent = `Avg: ${e.delay_avg_ms} ms`;
      document.getElementById('evDelaySub').textContent = `Last: ${e.delay_last_ms} | Max: ${e.delay_max_ms} | ACK: ${e.ack_rx}/${e.tx_total}`;
      document.getElementById('evSec').textContent = `Verified: ${e.sec_ok}`;
      document.getElementById('evSecSub').textContent = `TamperBlk: ${e.auth_fail} | ReplayBlk: ${e.replay_drop}`;
    }

    drawChart(s.history);

    const lb = document.getElementById('logbox');
    const atBottom = lb.scrollHeight - lb.scrollTop <= lb.clientHeight + 24;
    lb.innerHTML = s.logs.map(l => `<div class="${esc(l.cls || '')}">${esc(l.text)}</div>`).join('');
    if (atBottom) lb.scrollTop = lb.scrollHeight;
  } catch (e) {}
}

setInterval(refresh, 700);
refresh();
</script>
</body>
</html>
"""


class AppState:
    def __init__(self, port_label: str, cloud: dict):
        self.lock = threading.Lock()
        self.port = port_label
        self.cloud_enabled = bool(cloud.get("enabled"))
        self.last_data = None
        self.last_eval = None
        self.history = deque(maxlen=60)
        self.logs = deque(maxlen=150)

    def push_log(self, text: str, cls: str = ""):
        with self.lock:
            self.logs.append({"text": text, "cls": cls})

    def handle_event(self, ev: dict):
        with self.lock:
            t = ev["type"]
            if t == "data":
                self.last_data = ev
                self.history.append({"temp": ev["temp"], "hum": ev["hum"]})
                self.logs.append(
                    {
                        "text": f"[{ev['ts']}] DATA #{ev['seq']} T={ev['temp']:.2f}C H={ev['hum']:.2f}% {ev['filter']}/{ev['comp']} {ev['wire_bytes']}B PLR={ev['plr']}%",
                        "cls": "",
                    }
                )
            elif t == "eval":
                self.last_eval = ev
                self.logs.append(
                    {
                        "text": f"[{ev['ts']}] EVAL Pwr={ev['avg_power_mw']}mW E={ev['energy_per_pkt_uj']}uJ/p DelayAvg={ev['delay_avg_ms']}ms PLR={ev['plr_pct']}%",
                        "cls": "log-eval",
                    }
                )
            elif t == "sec":
                self.logs.append(
                    {
                        "text": f"[{ev['ts']}] SECURITY ALERT: {ev['evt']} seq={ev['seq']} (AuthBlk={ev['auth_fail']}, ReplayBlk={ev['replay_drop']})",
                        "cls": "log-sec",
                    }
                )
            elif t == "reply":
                self.logs.append({"text": f"[{ev['ts']}] SERVER -> {ev['msg']}", "cls": "log-reply"})

    def snapshot(self) -> dict:
        with self.lock:
            return {
                "port": self.port,
                "cloud_enabled": self.cloud_enabled,
                "last_data": self.last_data,
                "last_eval": self.last_eval,
                "history": list(self.history),
                "logs": list(self.logs),
            }


def send_uart_cmd(ser, cmd: str):
    cs = calc_xor_checksum(cmd)
    frame = f"${cmd}*{cs:02X}\r\n".encode("ascii", errors="ignore")
    ser.write(frame)
    ser.flush()


def is_gateway_port(port):
    description = f"{port.description} {port.manufacturer or ''}".lower()
    return any(name in description for name in ("j-link", "jlink", "silicon labs", "efr"))


def resolve_serial_port(explicit_port):
    if explicit_port:
        return explicit_port
    if list_ports is None:
        return None
    ports = list(list_ports.comports())
    if not ports:
        return None
    for p in ports:
        if is_gateway_port(p):
            print(f"[AUTO] Chon cong J-Link/Silicon Labs: {p.device} ({p.description})")
            return p.device
    if len(ports) == 1:
        print(f"[AUTO] Chon cong duy nhat: {ports[0].device} ({ports[0].description})")
        return ports[0].device
    print("\nDanh sach cong COM/Serial dang ket noi:")
    for idx, p in enumerate(ports, 1):
        print(f"  [{idx}] {p.device} - {p.description}")
    while True:
        choice = input("Nhap so thu tu hoac ten cong (vd COM5): ").strip()
        if choice.isdigit():
            i = int(choice) - 1
            if 0 <= i < len(ports):
                return ports[i].device
        elif choice:
            return choice


def make_handler(state: AppState, ser, demo_mode: bool):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format, *args):
            return

        def _send_json(self, code: int, obj: dict):
            raw = json.dumps(obj).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            self.wfile.write(raw)

        def do_GET(self):
            if self.path == "/" or self.path.startswith("/?"):
                raw = HTML_PAGE.encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(raw)))
                self.end_headers()
                self.wfile.write(raw)
            elif self.path == "/api/state":
                self._send_json(200, state.snapshot())
            else:
                self.send_error(404)

        def do_POST(self):
            if self.path != "/api/cmd":
                self.send_error(404)
                return
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)
            try:
                cmd = str(json.loads(raw).get("cmd", "")).strip()
            except Exception:
                self._send_json(400, {"ok": False, "error": "Invalid JSON"})
                return
            if not cmd:
                self._send_json(400, {"ok": False, "error": "Empty command"})
                return
            if demo_mode or ser is None:
                state.push_log(f"[{now_iso()}] [DEMO] PC -> {cmd}", "log-reply")
                self._send_json(200, {"ok": True})
                return
            try:
                send_uart_cmd(ser, cmd)
                state.push_log(f"[{now_iso()}] PC -> {cmd}", "log-reply")
                self._send_json(200, {"ok": True})
            except OSError as exc:
                self._send_json(500, {"ok": False, "error": str(exc)})

    return Handler


class ReusableHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True


def run_dashboard(args, stop_evt, on_ready=None):
    base_dir = get_base_dir()
    cloud = {"enabled": 0}
    ser = None

    if args.demo:
        port_label = "DEMO"
        state = AppState(port_label, cloud)
        state.push_log("[DEMO] Che do xem thu giao dien offline (khong ghi CSV/Cloud).", "log-eval")

        def demo_loop():
            seq = 1
            while not stop_evt.is_set():
                t = 28.4 + 0.6 * math.sin(seq * 0.25)
                h = 64.5 + 1.8 * math.cos(seq * 0.20)
                wlen = 10 if (seq % 10 == 1) else 8
                seg = 2 if wlen == 10 else 1
                state.handle_event(
                    {
                        "type": "data",
                        "ts": now_iso(),
                        "src": "0x2003",
                        "seq": seq,
                        "temp": round(t, 2),
                        "hum": round(h, 2),
                        "valid": 1,
                        "alert": 0,
                        "filter": "MovAvg",
                        "filter_id": 1,
                        "comp": "DELTA",
                        "comp_id": 2,
                        "is_delta": 1 if wlen == 8 else 0,
                        "sec": 1,
                        "wire_bytes": wlen,
                        "raw_bytes": 19,
                        "save_pct": round((19 - wlen) * 100.0 / 19.0, 1),
                        "segments": seg,
                        "relayed": 1,
                        "dec_us": 562,
                        "rx_ok": seq,
                        "lost": 0,
                        "plr": 0.0,
                    }
                )
                if seq % 5 == 0:
                    state.handle_event(
                        {
                            "type": "eval",
                            "ts": now_iso(),
                            "src": "0x2003",
                            "tx_total": seq,
                            "ack_rx": seq,
                            "delay_last_ms": 82,
                            "delay_avg_ms": 84,
                            "delay_max_ms": 115,
                            "avg_power_mw": 25.4,
                            "energy_per_pkt_uj": 772,
                            "total_energy_mj": seq * 50,
                            "enc_us": 518,
                            "dec_us": 562,
                            "rx_ok": seq,
                            "lost": 0,
                            "plr_pct": 0.0,
                            "sec_ok": seq,
                            "auth_fail": 0,
                            "replay_drop": 0,
                            "comp_save_pct": 56.8,
                        }
                    )
                seq += 1
                stop_evt.wait(1.2)

        rx_thread = threading.Thread(target=demo_loop, daemon=True)
        rx_thread.start()
    else:
        if serial is None:
            raise RuntimeError("Thiếu thư viện pyserial. Chạy: python -m pip install pyserial")

        port_path = resolve_serial_port(args.serial_port)
        if not port_path:
            raise RuntimeError("Không tìm thấy cổng COM. Hãy cắm board btmesh_server qua USB.")

        cloud = load_cloud_config(os.path.join(base_dir, "cloud_config.ini"))
        try:
            ser = serial.Serial(port_path, baudrate=115200, timeout=0.1)
        except OSError as exc:
            raise RuntimeError(f"Không mở được {port_path}. Nếu cổng đang được dùng, hãy đóng ứng dụng đó.\n{exc}") from exc

        try:
            init_csv_files(base_dir)
        except OSError:
            ser.close()
            raise

        state = AppState(port_path, cloud)

        def rx_loop():
            while not stop_evt.is_set():
                try:
                    raw = ser.readline()
                except Exception as exc:
                    state.push_log(f"[{now_iso()}] UART ERR: {exc}", "log-sec")
                    break
                if not raw:
                    continue
                line = raw.decode("utf-8", errors="replace").strip()
                if not line:
                    continue
                body = verify_framed_line(line)
                if body is not None:
                    process_telemetry_body(
                        body, cloud, base_dir, allow_cloud=True, on_event=state.handle_event
                    )
                elif line.startswith("["):
                    state.push_log(f"(log) {line}")

        rx_thread = threading.Thread(target=rx_loop, daemon=True)
        rx_thread.start()
        try:
            send_uart_cmd(ser, "PING")
        except Exception:
            pass

    try:
        try:
            server = ReusableHTTPServer(("127.0.0.1", args.port), make_handler(state, ser, args.demo))
        except OSError as exc:
            raise RuntimeError(f"Không mở được cổng HTTP {args.port}. Hãy đóng gateway đang chạy rồi thử lại.\n{exc}") from exc

        with server:
            url = f"http://127.0.0.1:{server.server_port}"
            print(f"[GUI] Dang chay tai: {url}")
            print(f"[GUI] Thu muc du lieu: {base_dir}")
            print(f"[GUI] Supabase Cloud: {'ON (' + cloud['device_id'] + ')' if cloud['enabled'] else 'OFF'}")
            if on_ready is not None:
                on_ready(url)
            if not args.no_browser:
                threading.Thread(target=webbrowser.open, args=(url,), daemon=True).start()

            server.timeout = 0.25
            while not stop_evt.is_set():
                server.handle_request()
    finally:
        stop_evt.set()
        rx_thread.join(timeout=1.0)
        if ser is not None:
            ser.close()


def show_board_picker(args):
    from queue import Empty, SimpleQueue
    import tkinter as tk
    from tkinter import ttk

    root = tk.Tk()
    root.title("BLE Mesh PC Gateway")
    root.resizable(False, False)
    panel = ttk.Frame(root, padding=16)
    panel.grid()
    ttk.Label(panel, text="Cổng COM của board btmesh_server").grid(row=0, column=0, columnspan=3, sticky="w")

    ports = []
    stop_evt = None
    closing = False
    dashboard_url = ""
    messages = SimpleQueue()
    picker = ttk.Combobox(panel, state="readonly", width=50)
    picker.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(4, 12))
    status = tk.StringVar()
    ttk.Label(panel, textvariable=status, wraplength=410).grid(row=3, column=0, columnspan=3, sticky="w", pady=(12, 0))

    def refresh_ports():
        selected = picker.get()
        ports[:] = sorted(list_ports.comports(), key=lambda port: not is_gateway_port(port)) if list_ports else []
        labels = [f"{port.device} — {port.description}" for port in ports]
        picker.configure(values=labels)
        if ports:
            picker.current(labels.index(selected) if selected in labels else 0)
            connect_button.state(["!disabled"])
            status.set("Chọn cổng của board rồi bấm Kết nối.")
        else:
            picker.set("")
            connect_button.state(["disabled"])
            status.set("Chưa thấy cổng COM. Cắm board qua USB rồi bấm Làm mới.")

    def start(demo=False):
        nonlocal stop_evt
        port = None if demo else ports[picker.current()].device
        session = argparse.Namespace(serial_port=port, port=args.port, no_browser=args.no_browser, demo=demo)
        stop_evt = threading.Event()

        def worker(event):
            error = None
            try:
                run_dashboard(session, event, lambda url: messages.put(("ready", url)))
            except Exception as exc:
                error = str(exc)
            finally:
                messages.put(("finished", error))

        picker.state(["disabled"])
        refresh_button.state(["disabled"])
        demo_button.state(["disabled"])
        connect_button.configure(text="Ngắt kết nối", command=stop)
        connect_button.state(["!disabled"])
        status.set("Đang mở chế độ demo…" if demo else f"Đang kết nối {port}…")
        threading.Thread(target=worker, args=(stop_evt,), daemon=True).start()

    def stop():
        stop_evt.set()
        connect_button.state(["disabled"])
        browser_button.state(["disabled"])
        status.set("Đang dừng dashboard…")

    def close():
        nonlocal closing
        if stop_evt is None:
            root.destroy()
        else:
            closing = True
            stop()

    def poll_messages():
        nonlocal stop_evt, dashboard_url
        try:
            event, message = messages.get_nowait()
        except Empty:
            pass
        else:
            if event == "ready":
                if not stop_evt.is_set():
                    dashboard_url = message
                    status.set(f"Dashboard đang chạy tại {dashboard_url}")
                    browser_button.state(["!disabled"])
            else:
                if closing:
                    root.destroy()
                    return
                stop_evt = None
                dashboard_url = ""
                picker.state(["!disabled"])
                refresh_button.state(["!disabled"])
                demo_button.state(["!disabled"])
                browser_button.state(["disabled"])
                connect_button.configure(text="Kết nối", command=start)
                refresh_ports()
                if message:
                    status.set(message)
        root.after(100, poll_messages)

    refresh_button = ttk.Button(panel, text="Làm mới", command=refresh_ports)
    refresh_button.grid(row=1, column=2, padx=(8, 0), pady=(4, 12))
    connect_button = ttk.Button(panel, text="Kết nối", command=start)
    connect_button.grid(row=2, column=0, sticky="ew")
    demo_button = ttk.Button(panel, text="Chạy demo", command=lambda: start(demo=True))
    demo_button.grid(row=2, column=1, sticky="ew", padx=8)
    browser_button = ttk.Button(panel, text="Mở dashboard", command=lambda: webbrowser.open(dashboard_url))
    browser_button.grid(row=2, column=2, sticky="ew")
    browser_button.state(["disabled"])

    refresh_ports()
    root.protocol("WM_DELETE_WINDOW", close)
    root.after(100, poll_messages)
    root.mainloop()


def main() -> int:
    ap = argparse.ArgumentParser(description="Cross-platform Web GUI for BLE-Mesh Cau 3 (Windows & Linux)")
    ap.add_argument("serial_port", nargs="?", help="COM port (e.g. COM5) or /dev/ttyACM0")
    ap.add_argument("--port", type=int, default=8765, help="HTTP port for GUI (default 8765)")
    ap.add_argument("--no-browser", action="store_true", help="Do not open browser automatically")
    ap.add_argument("--demo", action="store_true", help="Run offline UI preview with simulated telemetry")
    args = ap.parse_args()

    if getattr(sys, "frozen", False) and not (args.demo or args.serial_port):
        show_board_picker(args)
        return 0

    try:
        run_dashboard(args, threading.Event())
    except KeyboardInterrupt:
        pass
    except (OSError, RuntimeError) as exc:
        print(f"[ERROR] {exc}")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
