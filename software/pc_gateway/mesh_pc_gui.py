#!/usr/bin/env python3
"""
Web GUI Dashboard for BLE Mesh Cau 3 on Linux (zero external dependencies).
Reuses serial/CSV/Supabase logic from mesh_pc_app_linux.py and serves an
interactive dashboard on http://127.0.0.1:8765.

Usage:
  python3 mesh_pc_gui.py [/dev/ttyACM0] [--port 8765] [--no-browser]
"""

import argparse
from collections import deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
import select
import sys
import threading
import webbrowser

import mesh_pc_app_linux as cli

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
    lb.innerHTML = s.logs.map(l => `<div class="${l.cls || ''}">${l.text}</div>`).join('');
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
    def __init__(self, port_path: str, cloud: dict):
        self.lock = threading.Lock()
        self.port = port_path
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


def make_handler(state: AppState, fd: int):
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
            try:
                cli.send_uart_cmd(fd, cmd)
                state.push_log(f"[{cli.now_iso()}] PC -> {cmd}", "log-reply")
                self._send_json(200, {"ok": True})
            except OSError as exc:
                self._send_json(500, {"ok": False, "error": str(exc)})

    return Handler


class ReusableHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True


def main() -> int:
    ap = argparse.ArgumentParser(description="Linux Web GUI for BLE Mesh Cau 3")
    ap.add_argument("serial_port", nargs="?", help="Path to server serial port (default auto-detect)")
    ap.add_argument("--port", type=int, default=8765, help="HTTP port for GUI (default 8765)")
    ap.add_argument("--no-browser", action="store_true", help="Do not open browser automatically")
    args = ap.parse_args()

    base_dir = os.path.dirname(os.path.abspath(__file__))
    cloud = cli.load_cloud_config(os.path.join(base_dir, "cloud_config.ini"))
    cli.init_csv_files(base_dir)

    port_path = cli.resolve_serial_port(args.serial_port)
    try:
        fd = cli.open_serial_port(port_path)
    except OSError as exc:
        print(f"[ERROR] Khong the mo cong {port_path}: {exc}")
        return 1

    state = AppState(port_path, cloud)
    stop_evt = threading.Event()

    def rx_loop():
        buf = bytearray()
        while not stop_evt.is_set():
            r, _, _ = select.select([fd], [], [], 0.1)
            if not r:
                continue
            try:
                chunk = os.read(fd, 256)
            except BlockingIOError:
                continue
            except OSError:
                break
            if not chunk:
                continue
            for b in chunk:
                if b in (10, 13):
                    if buf:
                        line = buf.decode("utf-8", errors="replace").strip()
                        buf.clear()
                        body = cli.verify_framed_line(line)
                        if body is not None:
                            cli.process_telemetry_body(
                                body, cloud, base_dir, allow_cloud=True, on_event=state.handle_event
                            )
                        elif line.startswith("["):
                            state.push_log(f"(log) {line}")
                elif len(buf) < 511:
                    buf.append(b)
                else:
                    buf.clear()

    rx_thread = threading.Thread(target=rx_loop, daemon=True)
    rx_thread.start()
    cli.send_uart_cmd(fd, "PING")

    try:
        server = ReusableHTTPServer(("127.0.0.1", args.port), make_handler(state, fd))
    except OSError as exc:
        stop_evt.set()
        rx_thread.join(timeout=1.0)
        os.close(fd)
        print(f"[ERROR] Cong HTTP {args.port} dang ban ({exc}).")
        print(f"        Tat ban GUI cu bang: pkill -f mesh_pc_gui.py")
        print(f"        Hoac doi port khac:  python3 {sys.argv[0]} --port 8766")
        return 1
    url = f"http://127.0.0.1:{args.port}"
    print(f"[GUI] Dang chay tai: {url}")
    print("[GUI] Nhan Ctrl+C de dung.")
    if not args.no_browser:
        threading.Timer(0.4, lambda: webbrowser.open(url)).start()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop_evt.set()
        server.server_close()
        rx_thread.join(timeout=1.0)
        os.close(fd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
