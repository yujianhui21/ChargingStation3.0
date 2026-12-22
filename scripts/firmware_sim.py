#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
firmware_sim.py - ChargingStation3.0 固件协议模拟器（无硬件回归测试用）

镜像 fix/audit-defects 分支修复后的固件协议行为，供 test_firmware_sim.py 在
本机回环上验证（无需 ESP32 真机）：
  - REST /api/*：状态解析（类型安全）、空 body 守卫、限流（5 写/10 读每秒，
    per-IP 槽位驱逐重置）、路由精确匹配、错误信封、200 响应体
  - WebSocket /ws：switch/config 消息 → 命令队列 → "主循环" drain 应用 + 广播
  - OTA TCP 3232：断点续传（进度绑定目标分区 label）、MD5 回读校验

这不是固件的逐行移植，而是协议语义的可执行规格：测试断言的行为必须与
src/web_server.cpp / src/ota_service.cpp 的修复后逻辑一致。
"""
import base64
import hashlib
import json
import socket
import struct
import threading
import time

SWITCH_KEYS = ["typeC32", "typeC1", "usbA", "fan", "fanTemp", "chargeLed"]
API_DOC_URL = "https://github.com/yujianhui21/ChargingStation3.0/blob/main/docs/api.md"
FIRMWARE_VERSION = "3.0.0"

# ---------------------------------------------------------------- 共享状态


class SimState:
    def __init__(self):
        self.lock = threading.Lock()
        self.switches = {k: False for k in SWITCH_KEYS}
        self.config = {
            "cityCode": "101280101", "qWeatherKey": "", "qWeatherApiHost": "",
            "timeZone": 8, "ntpServer": "pool.ntp.org", "syncTime": 1.0,
        }
        self.ntc_fault = False
        self.reboot_pending = False
        self.reset_pending = False
        # OTA 续传进度（NVS 镜像）：off/md5/part
        self.ota_off = 0
        self.ota_md5 = ""
        self.ota_part = ""
        self.ota_buf = None              # 已写入部分的内存镜像（断点续传跨连接保留）
        self.ota_target_part = "app1"   # 模拟 esp_ota_get_next_update_partition
        self.ws_clients = []            # 已连接 WS（用于广播）
        self.broadcasts = []            # 测试用：记录最近广播


STATE = SimState()


def parse_state_json(v):
    """镜像 apiParseStateJson：仅 true/"1" 开，其余（字符串其他值/数字/数组/对象/缺失）按关。"""
    if isinstance(v, bool):
        return v
    if isinstance(v, str):
        return v in ("1", "true")
    return False


def switches_json():
    return {k: STATE.switches[k] for k in SWITCH_KEYS}


# ---------------------------------------------------------------- 命令队列（镜像 webServerDrainCommands）

_cmd_queue = []
_qlock = threading.Lock()


def enqueue_command(ctype, state, arg=None):
    with _qlock:
        _cmd_queue.append({"type": ctype, "state": state, "arg": arg})


def drain_commands():
    """模拟主循环消费：应用开关/配置并向所有 WS 客户端广播。"""
    with _qlock:
        cmds = list(_cmd_queue)
        _cmd_queue.clear()
    for cmd in cmds:
        if cmd["type"] == "reboot":
            STATE.reboot_pending = True
        elif cmd["type"] == "reset":
            STATE.reset_pending = True
        elif cmd["type"] == "config":
            try:
                c = json.loads(cmd["arg"]) if cmd["arg"] else {}
            except ValueError:
                continue
            if "c" in c: STATE.config["cityCode"] = c["c"]
            if "k" in c: STATE.config["qWeatherKey"] = c["k"]
            if "h" in c: STATE.config["qWeatherApiHost"] = c["h"]
            if "t" in c: STATE.config["timeZone"] = c["t"]
            if "n" in c: STATE.config["ntpServer"] = c["n"]
            if "s" in c: STATE.config["syncTime"] = c["s"]
            _broadcast({"config": dict(STATE.config)})
        else:
            if cmd["type"] in SWITCH_KEYS:
                STATE.switches[cmd["type"]] = bool(cmd["state"])
            _broadcast({"switches": switches_json()})


def _broadcast(obj):
    STATE.broadcasts.append(obj)
    dead = []
    for cli in list(STATE.ws_clients):
        try:
            cli["send_text"](json.dumps(obj, separators=(",", ":")))
        except Exception:
            dead.append(cli)
    for cli in dead:
        if cli in STATE.ws_clients:
            STATE.ws_clients.remove(cli)


# ---------------------------------------------------------------- 限流（镜像 apiRateLimitOk）

_rate_slots = [{"ip": 0, "window": 0, "w": 0, "r": 0} for _ in range(8)]
_rlock = threading.Lock()


def rate_limit_ok(ip_key, is_write):
    now = int(time.monotonic() * 1000)
    with _rlock:
        idx = -1
        for i, s in enumerate(_rate_slots):
            if s["ip"] == ip_key:
                idx = i
                break
        if idx < 0:
            for i, s in enumerate(_rate_slots):
                if s["ip"] == 0:
                    idx = i
                    break
            if idx < 0:
                idx = 0
                for i in range(1, 8):
                    if _rate_slots[i]["window"] < _rate_slots[idx]["window"]:
                        idx = i
            _rate_slots[idx]["ip"] = ip_key
            _rate_slots[idx]["window"] = now   # 新 IP 接管：重置窗口与计数（修复点）
            _rate_slots[idx]["w"] = 0
            _rate_slots[idx]["r"] = 0
        s = _rate_slots[idx]
        if now - s["window"] >= 1000:
            s["window"] = now
            s["w"] = 0
            s["r"] = 0
        if is_write:
            s["w"] += 1
            return s["w"] <= 5
        s["r"] += 1
        return s["r"] <= 10


# ---------------------------------------------------------------- HTTP 服务器（镜像 REST 路由）

def _path_of(url):
    q = url.find("?")
    return url[:q] if q >= 0 else url


def _error(code, msg, param=None, http_code=400):
    err = {"code": code, "message": msg, "doc": API_DOC_URL}
    if param:
        err["param"] = param
    return http_code, {"error": err}


def handle_rest(method, url, headers, body, ip_key):
    path = _path_of(url)
    is_write = method == "POST"
    if not rate_limit_ok(ip_key, is_write):
        retry = 5 if is_write else 10
        return _error("rate_limited",
                      "%s rate limit exceeded (%d/s); retry after 1s" %
                      ("write" if is_write else "read", retry), None, 429), {"Retry-After": "1"}

    if method == "GET" and path == "/api/status":
        return 200, {"switches": switches_json(), "powerW": 0.0, "temperatureC": 25.0,
                     "ready": True, "ntcFault": STATE.ntc_fault, "wifiProvisioned": True,
                     "mainPower": {"voltage": 0.0, "current": 0.0, "power": 0.0},
                     "group1": {"voltage": 0.0, "current": 0.0, "power": 0.0},
                     "group2": {"voltage": 0.0, "current": 0.0, "power": 0.0},
                     "group3": {"voltage": 0.0, "current": 0.0, "power": 0.0},
                     "usbA4": {"voltage": 0.0}, "usbA5": {"voltage": 0.0},
                     "systemTemp": 25.0, "rssi": -50}
    if method == "GET" and path == "/api/info":
        return 200, {"name": "多协议桌面充电站3.0", "model": "CS-3.0",
                     "deviceType": "充电站",
                     "fw": FIRMWARE_VERSION, "contract": "1.0", "mac": "AA:BB:CC:DD:EE:FF",
                     "ports": {k: {"name": k} for k in SWITCH_KEYS}}
    if method == "GET" and path == "/api":
        return 200, {"api": "1.0", "docs": API_DOC_URL,
                     "endpoints": [{"method": m, "path": p} for m, p in
                                   [("GET", "/api/status"), ("GET", "/api/info"),
                                    ("POST", "/api/switch"), ("POST", "/api/reboot"),
                                    ("POST", "/api/reset")]]}
    if method == "POST" and path == "/api/switch":
        ct = (headers.get("content-type") or "").lower()
        type_val = None
        state_val = None
        have_type = have_state = False
        if ct.startswith("application/json"):
            if not body:
                # 修复点：空 body 不解析残留缓冲，直接 400
                return _error("missing_param", "missing or truncated JSON body"), {}
            try:
                doc = json.loads(body.decode("utf-8", "replace"))
            except ValueError:
                return _error("missing_param", "malformed JSON body"), {}
            if not isinstance(doc, dict):
                return _error("missing_param", "malformed JSON body"), {}
            if "type" in doc and doc["type"] is not None:
                type_val = doc["type"] if isinstance(doc["type"], str) else str(doc["type"])
                have_type = True
            if "state" in doc and doc["state"] is not None:
                have_state = True
                state_val = parse_state_json(doc["state"])   # 修复点：类型安全
        else:
            # form：query 参数不算（镜像 getParam(post=true)）
            params = {}
            for pair in body.decode("utf-8", "replace").split("&"):
                if "=" in pair:
                    k, v = pair.split("=", 1)
                    params[k] = v
            if "type" in params:
                type_val, have_type = params["type"], True
            if "state" in params:
                have_state = True
                state_val = params["state"] in ("1", "true")
        if not have_type:
            return _error("missing_param", "missing param: type", "type")
        if not have_state:
            return _error("missing_param", "missing param: state", "state")
        if type_val not in SWITCH_KEYS:
            return _error("invalid_type",
                          "unknown switch type '%s'; valid: %s" % (type_val[:16], ",".join(SWITCH_KEYS)),
                          "type")
        enqueue_command(type_val, state_val)
        drain_commands()   # 模拟主循环随请求间隙消费 + 广播
        resp = switches_json()
        resp[type_val] = bool(state_val)   # 200 体反映请求值（镜像 docResp 覆盖）
        return 200, {"switches": resp}
    if method == "POST" and path == "/api/reboot":
        enqueue_command("reboot", False)
        drain_commands()
        return 200, {"ok": True, "rebooting": True}
    if method == "POST" and path == "/api/reset":
        enqueue_command("reset", False)
        drain_commands()
        return 200, {"ok": True, "resetting": True}
    if path.startswith("/api"):
        return _error("not_found", "no such API", "path", 404)
    return _error("not_found", "no such API", "path", 404)


def _recv_request(conn):
    """读取一个 HTTP 请求：请求行 + 头 + Content-Length body。返回 (method,url,headers,body) 或 None。"""
    buf = b""
    while b"\r\n\r\n" not in buf:
        chunk = conn.recv(4096)
        if not chunk:
            return None
        buf += chunk
        if len(buf) > 65536:
            return None
    head, _, rest = buf.partition(b"\r\n\r\n")
    lines = head.decode("latin-1").split("\r\n")
    if not lines or not lines[0]:
        return None
    method, url, _ = lines[0].split(" ", 2)
    headers = {}
    for line in lines[1:]:
        if ":" in line:
            k, v = line.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    body = rest
    clen = int(headers.get("content-length", "0") or 0)
    while len(body) < clen:
        chunk = conn.recv(4096)
        if not chunk:
            break
        body += chunk
    return method, url, headers, body[:clen]


def _send_response(conn, code, obj, extra_headers=None):
    payload = json.dumps(obj, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    reason = {200: "OK", 400: "Bad Request", 404: "Not Found", 429: "Too Many Requests"}.get(code, "OK")
    head = "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\nConnection: close\r\n" % (
        code, reason, len(payload))
    for k, v in (extra_headers or {}).items():
        head += "%s: %s\r\n" % (k, v)
    head += "\r\n"
    conn.sendall(head.encode("latin-1") + payload)


def http_server(port_holder, ready_evt):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(16)
    port_holder["http"] = srv.getsockname()[1]
    ready_evt.set()
    while True:
        try:
            conn, addr = srv.accept()
        except OSError:
            return
        ip_key = struct.unpack("<I", socket.inet_aton(addr[0]))[0]

        def serve(c=conn, ik=ip_key):
            try:
                req = _recv_request(c)
                if req:
                    method, url, headers, body = req
                    res = handle_rest(method, url, headers, body, ik)
                    if isinstance(res[0], int):
                        code, obj = res
                        extra = {}
                    else:
                        (code, obj), extra = res
                    _send_response(c, code, obj, extra)
            except Exception:
                pass
            finally:
                try:
                    c.close()
                except Exception:
                    pass
        threading.Thread(target=serve, daemon=True).start()


# ---------------------------------------------------------------- WebSocket 服务器（镜像 WS 命令队列路径）

WS_GUID = "258EAFA5-E914-4DA7-45E8-93C94FA3F4F0"


def _ws_read_frame(conn):
    """读取一个客户端帧（已掩码）。返回 (opcode, payload) 或 None。仅支持单帧文本/关闭。"""
    def recvn(n):
        buf = b""
        while len(buf) < n:
            chunk = conn.recv(n - len(buf))
            if not chunk:
                return None
            buf += chunk
        return buf
    hdr = recvn(2)
    if not hdr:
        return None
    b1, b2 = hdr[0], hdr[1]
    opcode = b1 & 0x0F
    masked = (b2 & 0x80) != 0
    ln = b2 & 0x7F
    if ln == 126:
        ln = struct.unpack(">H", recvn(2))[0]
    elif ln == 127:
        ln = struct.unpack(">Q", recvn(8))[0]
    mask = recvn(4) if masked else None
    payload = recvn(ln) if ln else b""
    if payload is None:
        return None
    if mask:
        payload = bytes(p ^ mask[i % 4] for i, p in enumerate(payload))
    return opcode, payload


def _ws_send_text(conn, text):
    data = text.encode("utf-8")
    header = bytes([0x81])
    n = len(data)
    if n < 126:
        header += bytes([n])
    elif n < 65536:
        header += bytes([126]) + struct.pack(">H", n)
    else:
        header += bytes([127]) + struct.pack(">Q", n)
    conn.sendall(header + data)


def ws_server(port_holder, ready_evt):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", 0))
    srv.listen(8)
    port_holder["ws"] = srv.getsockname()[1]
    ready_evt.set()
    while True:
        try:
            conn, _ = srv.accept()
        except OSError:
            return
        threading.Thread(target=_ws_serve, args=(conn,), daemon=True).start()


def _ws_serve(conn):
    try:
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = conn.recv(4096)
            if not chunk:
                return
            buf += chunk
        head = buf.decode("latin-1")
        key = None
        for line in head.split("\r\n"):
            if line.lower().startswith("sec-websocket-key:"):
                key = line.split(":", 1)[1].strip()
        if not key:
            conn.close()
            return
        accept = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                      "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n" % accept).encode())
        cli = {"conn": conn, "send_text": lambda t, c=conn: _ws_send_text(c, t)}
        STATE.ws_clients.append(cli)
        # 连接即广播开关+配置（镜像 onEvent CONNECT）
        _ws_send_text(conn, json.dumps({"switches": switches_json()}, separators=(",", ":")))
        _ws_send_text(conn, json.dumps({"config": dict(STATE.config)}, separators=(",", ":")))
        while True:
            frame = _ws_read_frame(conn)
            if not frame:
                break
            opcode, payload = frame
            if opcode == 0x8:   # close
                break
            if opcode != 0x1:
                continue
            try:
                doc = json.loads(payload.decode("utf-8", "replace"))
            except ValueError:
                continue
            action = doc.get("action")
            if action == "switch":
                t = doc.get("type")
                t = t if isinstance(t, str) else str(t) if t is not None else ""
                s = parse_state_json(doc.get("state"))   # 修复点：WS 路径同样类型安全
                enqueue_command(t, s)
                drain_commands()
            elif action == "config":
                out = {}
                if "cityCode" in doc: out["c"] = doc["cityCode"]
                if "qWeatherKey" in doc: out["k"] = doc["qWeatherKey"]
                if "qWeatherApiHost" in doc: out["h"] = doc["qWeatherApiHost"]
                if "timeZone" in doc: out["t"] = doc["timeZone"]
                if "ntpServer" in doc: out["n"] = doc["ntpServer"]
                if "syncTime" in doc: out["s"] = doc["syncTime"]
                enqueue_command("config", False, json.dumps(out, separators=(",", ":")))
                drain_commands()
    except Exception:
        pass
    finally:
        for cli in list(STATE.ws_clients):
            if cli["conn"] is conn:
                STATE.ws_clients.remove(cli)
        try:
            conn.close()
        except Exception:
            pass


# ---------------------------------------------------------------- OTA 服务器（镜像修复后 ota_service）

OTA_PORT_FALLBACK = 3232


def ota_server(port_holder, ready_evt):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        srv.bind(("127.0.0.1", port_holder.get("ota_port", OTA_PORT_FALLBACK)))
    except OSError:
        srv.bind(("127.0.0.1", 0))
    srv.listen(4)
    port_holder["ota"] = srv.getsockname()[1]
    ready_evt.set()
    while True:
        try:
            conn, _ = srv.accept()
        except OSError:
            return
        threading.Thread(target=_ota_serve, args=(conn,), daemon=True).start()


def _ota_read_line(conn):
    data = b""
    while not data.endswith(b"\n"):
        chunk = conn.recv(1)
        if not chunk:
            return None
        data += chunk
        if len(data) > 512:
            return None
    return data.decode("utf-8", "replace").strip()


def _ota_serve(conn):
    try:
        conn.settimeout(10)
        line = _ota_read_line(conn)
        if not line or not line.startswith("S "):
            conn.sendall(b"E bad-request\n")
            return
        parts = line.split(" ", 2)
        if len(parts) < 3:
            conn.sendall(b"E bad-request\n")
            return
        total = int(parts[1])
        req_md5 = parts[2].strip().lower()
        if len(req_md5) != 32 or total <= 0:
            conn.sendall(b"E bad-request\n")
            return
        target = STATE.ota_target_part
        # 续传判定：MD5 相同 + 偏移有效 + 绑定同一目标分区（修复点）
        offset = 0
        buf = None
        if (STATE.ota_md5 == req_md5 and 0 < STATE.ota_off < total
                and STATE.ota_part == target):
            offset = STATE.ota_off
            buf = STATE.ota_buf
            if not isinstance(buf, bytearray) or len(buf) != total:
                buf = bytearray(total)   # 镜像缺失时退化为全零（仅协议测试）
        if buf is None:
            buf = bytearray(total)
        STATE.ota_buf = buf              # 跨连接保留已写入部分
        conn.sendall(("O %d\n" % offset).encode())
        written = offset
        while written < total:
            conn.settimeout(5)
            try:
                chunk = conn.recv(8192)
            except socket.timeout:
                chunk = b""
            if not chunk:
                # 断线：保存进度
                STATE.ota_off = written
                STATE.ota_md5 = req_md5
                STATE.ota_part = target
                return
            end = min(written + len(chunk), total)
            buf[written:end] = chunk[:end - written]
            written = end
            conn.sendall(("A %d\n" % written).encode())
        # 完成：MD5 回读校验（修复点）
        if hashlib.md5(bytes(buf)).hexdigest() == req_md5:
            conn.sendall(b"OK\n")
            STATE.ota_off = 0
            STATE.ota_md5 = ""
            STATE.ota_part = ""
            STATE.ota_buf = None
        else:
            conn.sendall(b"E md5-mismatch\n")
            STATE.ota_off = 0
            STATE.ota_md5 = ""
            STATE.ota_part = ""
            STATE.ota_buf = None
    except Exception:
        pass
    finally:
        try:
            conn.close()
        except Exception:
            pass


# ---------------------------------------------------------------- 启动/停止

def start_servers():
    """启动 HTTP/WS/OTA 三个模拟服务，返回 (ports, stop_fn)。"""
    ports = {}
    evts = [threading.Event() for _ in range(3)]
    targets = [(http_server, ports, evts[0]), (ws_server, ports, evts[1]), (ota_server, ports, evts[2])]
    threads = []
    for fn, ph, ev in targets:
        t = threading.Thread(target=fn, args=(ph, ev), daemon=True)
        t.start()
        threads.append(t)
        ev.wait(5)
    return ports, (lambda: None)


if __name__ == "__main__":
    ports, _ = start_servers()
    print("simulator ports:", ports)
    print("run: python scripts/test_firmware_sim.py --ports %d %d %d" %
          (ports["http"], ports["ws"], ports["ota"]))
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        pass
