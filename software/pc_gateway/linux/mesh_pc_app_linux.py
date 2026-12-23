#!/usr/bin/env python3
"""
Linux CLI Application for BLE Mesh Cau 3:
  - 2-way UART VCOM communication with btmesh_server (115200 8N1, stdlib termios)
  - Framed XOR checksum verification ($<BODY>*<XX>\\r\\n)
  - Local CSV database logging (mesh_sensor_data.csv, mesh_eval_report.csv, mesh_security_events.log)
  - Optional Cloud Upload to Supabase REST API over HTTPS (urllib)
  - Interactive remote configuration & Security/Performance evaluation

Usage:
  python3 mesh_pc_app_linux.py [/dev/ttyACM0]
  python3 mesh_pc_app_linux.py --selftest
"""

import glob
import json
import os
import select
import sys
import termios
import threading
import time
import urllib.error
import urllib.request

DEFAULT_SERVER_BY_ID = "/dev/serial/by-id/usb-Silicon_Labs_J-Link_Pro_OB_000440242510-if00"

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

print_lock = threading.Lock()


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
        "device_id": "Cau3_BLEMesh",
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
        with print_lock:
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

        with print_lock:
            print(
                f"\n+================ [BLE-MESH CAU 3 EVALUATION: 0x{src_addr}] ================+\n"
                f"| 1. ENERGY   : Avg={avg_power:.1f} mW | Per-Pkt={energy_per_pkt} uJ | Total={total_energy} mJ\n"
                f"| 2. LOSS PLR : RX={rx_ok} | Lost={lost} | PLR={plr_pct:.2f}% | CompSave={comp_save_pct:.1f}%\n"
                f"| 3. DELAY    : Last={delay_last} ms | Avg={delay_avg} ms | Max={delay_max} ms (ACK={ack_rx}/{tx_total})\n"
                f"| 4. SECURITY : Verified={sec_ok} | TamperBlk={auth_fail} | ReplayBlk={replay_drop} | {enc_us}/{dec_us}us\n"
                f"+======================================================================+\n",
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

        with print_lock:
            print(
                f"\n*** [{ts}] SECURITY ALERT: {evt} | src=0x{src} seq={seq} | "
                f"Total Blocked: Auth={auth_fail}, Replay={replay_drop} ***\n",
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
        with print_lock:
            print(f"[{ts}] SERVER -> {body}", flush=True)
        if on_event is not None:
            on_event({"type": "reply", "ts": ts, "msg": body})
        return True

    return False


def open_serial_port(port_path: str) -> int:
    fd = os.open(port_path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)

    # Raw 115200 8N1, no HW/SW flow control
    attrs[0] = 0  # iflag
    attrs[1] = 0  # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag
    attrs[3] = 0  # lflag
    attrs[4] = termios.B115200
    attrs[5] = termios.B115200
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIOFLUSH)
    return fd


def send_uart_cmd(fd: int, cmd: str):
    cs = calc_xor_checksum(cmd)
    frame = f"${cmd}*{cs:02X}\r\n".encode("utf-8")
    os.write(fd, frame)


def print_help():
    print(
        "\n--- [Lenh dieu khien tu PC -> Server -> BLE Mesh Client] ---\n"
        "  SET:PERIOD=2000    : Chu ky lay mau AHT20 (500..60000 ms)\n"
        "  SET:FILTER=1       : Bo loc DSP (0=RAW, 1=MovAvg, 2=EMA, 3=Median)\n"
        "  SET:COMPRESS=2     : Nen du lieu (0=NONE 19B, 1=BITPACK 10B, 2=DELTA 8B)\n"
        "  SET:SECURITY=1     : Bao mat E2E (0=OFF, 1=AES-128-CCM)\n"
        "  SET:THRESH=35.0    : Nguong canh bao nhiet do (C)\n"
        "  GET:NOW            : Doc AHT20 ngay lap tuc\n"
        "  GET:EVAL           : Lay bang danh gia 4 tieu chi ngay\n"
        "  TEST:TAMPER        : Demo tan cong sua doi bit (kiem thu MIC AES-CCM)\n"
        "  TEST:REPLAY        : Demo tan cong phat lai goi tin cu (Anti-Replay)\n"
        "  TEST:BADKEY        : Demo tan cong sai khoa ma hoa (Wrong Key)\n"
        "  RESET:STATS        : Reset thong ke danh gia\n"
        "  PING               : Kiem tra ket noi UART voi Server\n"
        "  HELP / QUIT        : Hien menu / Thoat\n"
        "------------------------------------------------------------\n",
        flush=True,
    )


def run_selftest(base_dir: str) -> int:
    print("[SELFTEST] Running Linux PC App protocol + CSV verification...")
    init_csv_files(base_dir)
    cloud = {"enabled": 0, "base_url": "", "api_key": "", "device_id": "Selftest"}

    samples = [
        "MESH_DATA,0002,15,28.50,65.20,1,0,1,2,1,1,8,19,1,1,42,15,0,0.00",
        "MESH_EVAL,0002,15,15,24,26,38,25.4,1142,381,45,42,15,0,0.00,15,1,1,57.89",
        "MESH_SEC,AUTH_FAIL,0002,16,1,0",
    ]
    for raw in samples:
        framed = f"${raw}*{calc_xor_checksum(raw):02X}"
        body = verify_framed_line(framed)
        if body is None or not process_telemetry_body(body, cloud, base_dir, allow_cloud=False):
            print(f"[SELFTEST] FAIL on: {raw}")
            return 1

    if verify_framed_line("$MESH_SEC,AUTH_FAIL,0002,16,1,0*00") is not None:
        print("[SELFTEST] FAIL: Bad checksum was not rejected!")
        return 1

    print("[SELFTEST] ALL 4 PC APP TESTS PASSED!")
    return 0


def resolve_serial_port(arg: str | None) -> str:
    if arg:
        if os.path.exists(arg):
            return arg
        if not arg.startswith("/dev/") and os.path.exists(f"/dev/{arg}"):
            return f"/dev/{arg}"
        return arg

    if os.path.exists(DEFAULT_SERVER_BY_ID):
        real_dev = os.path.realpath(DEFAULT_SERVER_BY_ID)
        print(f"Tu dong chon cong Server (440242510): {real_dev}")
        return real_dev

    ports = sorted(glob.glob("/dev/ttyACM*") + glob.glob("/dev/ttyUSB*"))
    if ports:
        print("Cac cong serial hien co:")
        for p in ports:
            print(f"  - {p}")
    port = input("Nhap cong serial cua btmesh_server (vd /dev/ttyACM0): ").strip()
    return port or "/dev/ttyACM0"


def main() -> int:
    base_dir = os.path.dirname(os.path.abspath(__file__))

    if len(sys.argv) >= 2 and sys.argv[1] == "--selftest":
        return run_selftest(base_dir)

    cloud = load_cloud_config(os.path.join(base_dir, "cloud_config.ini"))
    init_csv_files(base_dir)

    port_path = resolve_serial_port(sys.argv[1] if len(sys.argv) >= 2 else None)
    try:
        fd = open_serial_port(port_path)
    except OSError as exc:
        print(f"[ERROR] Khong the mo cong {port_path}: {exc}")
        return 1

    print("============================================================")
    print(" BLE-MESH CAU 3 | LINUX PC UART GATEWAY + CSV + CLOUD UPLOAD")
    print("============================================================")
    print(
        f"[OK] Da ket noi {port_path} @ 115200 8N1 | "
        f"Cloud={cloud['base_url'] if cloud['enabled'] else 'OFF (Local CSV)'}"
    )
    print_help()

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
                if b in (10, 13):  # \n or \r
                    if buf:
                        line = buf.decode("utf-8", errors="replace").strip()
                        buf.clear()
                        body = verify_framed_line(line)
                        if body is not None:
                            process_telemetry_body(body, cloud, base_dir, allow_cloud=True)
                        elif line.startswith("["):
                            with print_lock:
                                print(f"  (log) {line}", flush=True)
                elif len(buf) < 511:
                    buf.append(b)
                else:
                    buf.clear()

    t = threading.Thread(target=rx_loop, daemon=True)
    t.start()
    send_uart_cmd(fd, "PING")

    try:
        while True:
            try:
                cmd = input().strip()
            except EOFError:
                break
            if not cmd:
                continue
            upper = cmd.upper()
            if upper in ("QUIT", "EXIT"):
                break
            if upper == "HELP":
                print_help()
            else:
                send_uart_cmd(fd, cmd)
    except KeyboardInterrupt:
        pass
    finally:
        stop_evt.set()
        t.join(timeout=1.0)
        os.close(fd)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
