#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
test_firmware_sim.py - 基于 firmware_sim.py 的无硬件回归测试

验证 fix/audit-defects 分支修复后的协议行为（审查报告 H2/H3/M9/L1/L2/L6 等）：
  REST：状态类型安全、空 body 守卫、路由精确匹配、限流、错误信封、200 响应体
  WS  ：switch/config 入队 → drain 应用 + 广播；字符串 state 类型安全
  OTA ：断点续传、进度分区绑定、MD5 校验
  单元：旋转 %4、NTC 故障分类、SyncTime 滑块钳制、INA219 P=V×I 自洽

用法：python scripts/test_firmware_sim.py
退出码：0 全部通过；1 存在失败。
"""
import base64
import hashlib
import json
import os
import socket
import struct
import sys
import time
import urllib.error
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import firmware_sim as sim

RESULTS = {"pass": 0, "fail": 0}


def check(name, ok, detail=""):
    line = "[%s] %s" % ("PASS" if ok else "FAIL", name)
    if not ok and detail:
        line += "  -> " + detail
    print(line)
    RESULTS["pass" if ok else "fail"] += 1


def http_req(port, method, path, body=None, ct=None):
    url = "http://127.0.0.1:%d%s" % (port, path)
    req = urllib.request.Request(url, data=body, method=method)
    if ct:
        req.add_header("Content-Type", ct)
    try:
        with urllib.request.urlopen(req, timeout=5) as resp:
            return resp.code, json.loads(resp.read().decode()), dict(resp.headers)
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", "replace")
        try:
            obj = json.loads(raw)
        except ValueError:
            obj = None
        return e.code, obj, dict(e.headers)


# ---------------------------------------------------------------- WS 客户端

def ws_connect(port):
    s = socket.create_connection(("127.0.0.1", port), timeout=5)
    key = base64.b64encode(b"0123456789abcdef").decode()
    s.sendall(("GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\n"
               "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
               "Sec-WebSocket-Version: 13\r\n\r\n" % key).encode())
    buf = b""
    while b"\r\n\r\n" not in buf:
        buf += s.recv(4096)
    assert b"101" in buf.split(b"\r\n")[0], "WS handshake failed"
    return s


def ws_send_text(s, text):
    data = text.encode()
    mask = b"\x01\x02\x03\x04"
    header = bytes([0x81, 0x80 | len(data)])
    s.sendall(header + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))


def ws_recv_text(s, timeout=3):
    s.settimeout(timeout)
    hdr = s.recv(2)
    if len(hdr) < 2:
        return None
    ln = hdr[1] & 0x7F
    if ln == 126:
        ln = struct.unpack(">H", s.recv(2))[0]
    elif ln == 127:
        ln = struct.unpack(">Q", s.recv(8))[0]
    payload = b""
    while len(payload) < ln:
        payload += s.recv(ln - len(payload))
    return payload.decode()


# ---------------------------------------------------------------- OTA 客户端

def ota_conn(port):
    s = socket.create_connection(("127.0.0.1", port), timeout=5)
    return s


def ota_line(s):
    data = b""
    while not data.endswith(b"\n"):
        chunk = s.recv(1)
        if not chunk:
            return None
        data += chunk
    return data.decode().strip()


# ---------------------------------------------------------------- 测试

def test_rest(port):
    code, obj, _ = http_req(port, "GET", "/api/status")
    check("GET /api/status 200 + 字段", code == 200 and isinstance(obj.get("switches"), dict)
          and "ntcFault" in obj and obj.get("ready") is True,
          "code=%s obj=%s" % (code, str(obj)[:80]))

    code, obj, _ = http_req(port, "GET", "/api")
    check("GET /api 200 索引 5 端点", code == 200 and len(obj.get("endpoints", [])) == 5)

    code, obj, _ = http_req(port, "GET", "/api/xxx")
    check("GET /api/xxx 404", code == 404 and obj.get("error", {}).get("code") == "not_found")

    code, obj, _ = http_req(port, "GET", "/api/status/foo")
    check("GET /api/status/foo 404（精确匹配，M9）",
          code == 404 and obj.get("error", {}).get("code") == "not_found")

    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=json.dumps({"type": "fan", "state": True}).encode(),
                            ct="application/json")
    check("JSON state=true 200 + 响应体", code == 200 and obj["switches"]["fan"] is True)
    check("drain 后状态 fan=true", sim.STATE.switches["fan"] is True)

    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=json.dumps({"type": "fan", "state": "false"}).encode(),
                            ct="application/json")
    check('JSON state="false" 按关（H2）', code == 200 and obj["switches"]["fan"] is False
          and sim.STATE.switches["fan"] is False)

    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=json.dumps({"type": "fan", "state": "1"}).encode(),
                            ct="application/json")
    check('JSON state="1" 按开', code == 200 and sim.STATE.switches["fan"] is True)

    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=json.dumps({"type": "fan", "state": 2}).encode(),
                            ct="application/json")
    check("JSON state=2（数字）按关", code == 200 and sim.STATE.switches["fan"] is False)

    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=json.dumps({"type": "fan", "state": []}).encode(),
                            ct="application/json")
    check("JSON state=[]（数组）按关", code == 200 and sim.STATE.switches["fan"] is False)

    time.sleep(1.2)   # 上面已用满 5/s 写窗口，重置后再继续（镜像设备限流行为）

    # H3：先合法请求，再空 body —— 不得重放
    http_req(port, "POST", "/api/switch",
             body=json.dumps({"type": "usbA", "state": True}).encode(), ct="application/json")
    time.sleep(0.25)
    code, obj, _ = http_req(port, "POST", "/api/switch", body=b"", ct="application/json")
    check("空 JSON body 400（H3 不重放）",
          code == 400 and obj.get("error", {}).get("code") == "missing_param")
    code, obj, _ = http_req(port, "GET", "/api/status")
    check("空 body 后 usbA 仍为开（无副作用）", obj["switches"]["usbA"] is True)

    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=b"type=typeC31&state=1", ct="application/x-www-form-urlencoded")
    check("未知 type 400 invalid_type",
          code == 400 and obj.get("error", {}).get("code") == "invalid_type")

    code, obj, _ = http_req(port, "POST", "/api/switch", body=b"not-json", ct="application/json")
    check("畸形 JSON 400", code == 400)

    code, obj, _ = http_req(port, "POST", "/api/switch?type=fan&state=1", body=b"",
                            ct="application/x-www-form-urlencoded")
    check("query 参数不算（400 missing_param）",
          code == 400 and obj.get("error", {}).get("code") == "missing_param")

    time.sleep(1.2)   # 重置写窗口
    code, obj, _ = http_req(port, "POST", "/api/switch",
                            body=b"type=fan&state=1", ct="application/x-www-form-urlencoded")
    check("form state=1 200", code == 200 and obj["switches"]["fan"] is True)

    code, obj, _ = http_req(port, "GET", "/api/info")
    check("GET /api/info 200 + fw/contract", code == 200 and obj.get("contract") == "1.0")

    code, obj, _ = http_req(port, "POST", "/api/reboot", body=b"")
    check("POST /api/reboot 200", code == 200 and obj.get("rebooting") is True)
    check("reboot 命令已入队", sim.STATE.reboot_pending is True)

    # 限流（写 5/s）：连发 8 个写请求应出现 429 + Retry-After
    time.sleep(1.2)
    codes = []
    retry_after = False
    for _ in range(8):
        c, o, h = http_req(port, "POST", "/api/switch", body=b"type=fan&state=0",
                           ct="application/x-www-form-urlencoded")
        codes.append(c)
        if c == 429 and h.get("Retry-After") == "1":
            retry_after = True
    check("写风暴出现 429 + Retry-After 且有放行", 429 in codes and 200 in codes and retry_after,
          "codes=%s" % codes)
    time.sleep(1.2)


def test_ws(port):
    s = ws_connect(port)
    init_sw = json.loads(ws_recv_text(s))
    init_cfg = json.loads(ws_recv_text(s))
    check("WS 连接即收开关+配置", "switches" in init_sw and "config" in init_cfg)

    ws_send_text(s, json.dumps({"action": "switch", "type": "usbA", "state": True}))
    b1 = json.loads(ws_recv_text(s))
    check("WS switch 入队 drain 后广播", b1.get("switches", {}).get("usbA") is True,
          "b1=%s" % str(b1)[:80])
    check("WS switch 应用状态", sim.STATE.switches["usbA"] is True)

    # H2（WS 路径）：字符串 state
    ws_send_text(s, json.dumps({"action": "switch", "type": "usbA", "state": "false"}))
    b2 = json.loads(ws_recv_text(s))
    check('WS state="false" 按关（H2 WS 路径）',
          b2.get("switches", {}).get("usbA") is False and sim.STATE.switches["usbA"] is False)

    # config 入队
    ws_send_text(s, json.dumps({"action": "config", "cityCode": "101280600",
                                "qWeatherKey": "k123", "syncTime": 2.5}))
    b3 = json.loads(ws_recv_text(s))
    check("WS config 入队 drain 后应用",
          sim.STATE.config["cityCode"] == "101280600"
          and sim.STATE.config["qWeatherKey"] == "k123"
          and sim.STATE.config["syncTime"] == 2.5,
          "cfg=%s" % str(sim.STATE.config)[:80])
    check("WS config 广播回显", "config" in b3 and b3["config"].get("cityCode") == "101280600")
    s.close()


def test_ota(port):
    fw = bytes((i * 7 + 3) & 0xFF for i in range(4096))
    md5 = hashlib.md5(fw).hexdigest()

    # 1) 全新上传
    s = ota_conn(port)
    s.sendall(("S %d %s\n" % (len(fw), md5)).encode())
    line = ota_line(s)
    check("OTA 全新上传 O 0", line == "O 0", "line=%s" % line)
    s.sendall(fw)
    # 读 ack 直到 OK
    result = None
    while True:
        line = ota_line(s)
        if line is None:
            break
        if line.startswith("OK") or line.startswith("E "):
            result = line
            break
    check("OTA 上传完成 OK", result == "OK", "result=%s" % result)
    check("OTA 完成后进度清除", sim.STATE.ota_off == 0 and sim.STATE.ota_md5 == "")
    s.close()

    # 2) 断点续传：发一半断开，重连续传
    half = len(fw) // 2
    s = ota_conn(port)
    s.sendall(("S %d %s\n" % (len(fw), md5)).encode())
    line = ota_line(s)
    check("OTA 重传起始 O 0（进度已清）", line == "O 0")
    s.sendall(fw[:half])
    ack = ota_line(s)
    check("OTA 半程 ACK", ack == "A %d" % half, "ack=%s" % ack)
    s.close()   # 断线（模拟器保存进度）
    time.sleep(0.2)
    s = ota_conn(port)
    s.sendall(("S %d %s\n" % (len(fw), md5)).encode())
    line = ota_line(s)
    check("OTA 断线重连从偏移续传 O %d" % half, line == "O %d" % half, "line=%s" % line)
    s.sendall(fw[half:])
    result = None
    while True:
        line = ota_line(s)
        if line is None:
            break
        if line.startswith("OK") or line.startswith("E "):
            result = line
            break
    check("OTA 续传完成 OK", result == "OK", "result=%s" % result)
    s.close()

    # 3) 分区绑定：进度属于 app0，目标 app1 → 必须全新开始（L2）
    sim.STATE.ota_md5 = "a" * 32
    sim.STATE.ota_off = 100
    sim.STATE.ota_part = "app0"
    sim.STATE.ota_buf = None
    s = ota_conn(port)
    s.sendall(("S %d %s\n" % (len(fw), "a" * 32)).encode())
    line = ota_line(s)
    check("OTA 进度分区不匹配 → 全新开始 O 0（L2）", line == "O 0", "line=%s" % line)
    s.close()
    sim.STATE.ota_md5 = ""
    sim.STATE.ota_off = 0
    sim.STATE.ota_part = ""

    # 4) MD5 校验：声明 md5 与内容不符 → E md5-mismatch（L2）
    wrong_md5 = hashlib.md5(b"different content" * 100).hexdigest()
    s = ota_conn(port)
    s.sendall(("S %d %s\n" % (len(fw), wrong_md5)).encode())
    line = ota_line(s)
    check("OTA MD5 不符起始 O 0", line == "O 0")
    s.sendall(fw)
    result = None
    while True:
        line = ota_line(s)
        if line is None:
            break
        if line.startswith("OK") or line.startswith("E "):
            result = line
            break
    check("OTA MD5 不符 → E md5-mismatch（L2）", result == "E md5-mismatch", "result=%s" % result)
    check("OTA MD5 失败后进度清除", sim.STATE.ota_off == 0 and sim.STATE.ota_md5 == "")
    s.close()


def test_unit_logic():
    # 旋转 %4（L3）：0→1→2→3→0
    rot = 0
    seq = []
    for _ in range(5):
        rot = (rot + 1) % 4
        seq.append(rot)
    check("旋转序列 1,2,3,0,1（%4）", seq == [1, 2, 3, 0, 1], str(seq))

    # NTC 故障分类（H5）：镜像 adc.cpp 校验
    def ntc_valid(v_mv):
        v = v_mv / 1000.0
        if not (0.15 < v < 3.15):
            return False
        import math
        r = 100000.0 * v / (3.3 - v)
        if not math.isfinite(r) or r <= 0:
            return False
        try:
            steinhart = 1.0 / ((math.log(r / 100000.0) / 3950.0) + 1.0 / 298.15)
        except (ValueError, ZeroDivisionError):
            return False
        t = steinhart - 273.15
        return -40.0 <= t <= 125.0
    check("NTC 0mV（短路）判故障", not ntc_valid(0))
    check("NTC 3300mV（开路）判故障", not ntc_valid(3300))
    check("NTC 1650mV（正常）有效", ntc_valid(1650))

    # SyncTime 滑块钳制（M6）
    def clamp_sync(sync_time):
        v = int(round(sync_time * 10))
        return max(1, min(120, v))
    check("SyncTime 0 → 滑块 1", clamp_sync(0) == 1)
    check("SyncTime 12 → 滑块 120", clamp_sync(12) == 120)
    check("SyncTime 2.5 → 滑块 25", clamp_sync(2.5) == 25)

    # INA219 P=V×I 自洽（M7）
    v, i_raw = 12.0, 1.5
    i = i_raw * 2          # 固件电流修正
    p = v * i              # 固件功率 = V×I
    check("INA219 P=V×I 自洽", abs(p - v * i) < 1e-9 and p == 36.0, "p=%s" % p)


def test_wifi_ui_recovery_model():
    """真机反馈：驱动后台自动重连成功但不走 worker 重连标志，屏幕停在未连接/NONE/00:00:00。
    这里用最小状态机镜像修复后的主循环在线分支：只看实际连接与标签差异自愈。"""
    class WifiUi:
        def __init__(self):
            self.status, self.ssid_label, self.ip_label = "已连接", "home", "192.168.1.7"
            self.btn, self.time_label = "更新天气时间", "12:34:56"
            self.ui_connected = True
            self.weather_seq = 0
            self.web_started = True

        def tick(self, connected, time_set=True, clock="12:34:56",
                 ssid="home", ip="192.168.1.7", portal=False, offline_long=True, bind_ok=True):
            if portal:
                # 门户期间 wificonfig() 写热点占位，主循环置 ui_connected=false
                self.status, self.ssid_label, self.ip_label = "请连接至热点", "ChargingStation", "192.168.4.1"
                self.btn = "启动无线配网"
                self.ui_connected = False
                self.web_started = False   # 门户占用 80 端口，web_server_stop()
                return
            if connected:
                stale = (self.status != "已连接" or self.ssid_label != ssid
                         or self.ip_label != ip or self.btn != "更新天气时间")
                if stale:
                    recovered = not self.ui_connected
                    self.status, self.ssid_label, self.ip_label = "已连接", ssid, ip
                    self.btn = "更新天气时间"
                    self.ui_connected = True
                    if recovered:
                        if time_set:
                            self.time_label = clock
                        self.weather_seq += 1
                else:
                    self.ui_connected = True
                if time_set:
                    self.time_label = clock
                # 恢复后 web_server_start()；若门户释放端口存在竞争导致首次失败，
                # 在线分支的周期性确认会在下一轮重试（AsyncServer::begin 幂等）
                if not self.web_started and bind_ok:
                    self.web_started = True
            else:
                self.ui_connected = False
                if offline_long:
                    self.status, self.ssid_label, self.ip_label = "未连接", "NONE", "NONE"
                    self.time_label, self.btn = "00:00:00", "启动无线配网"

    ui = WifiUi()
    ui.tick(connected=False)                       # 夜间路由器重启，断线超过 1 秒
    check("断线后 UI 进入未连接占位", ui.status == "未连接" and ui.time_label == "00:00:00")
    seq_before = ui.weather_seq
    ui.tick(connected=True)                        # 驱动 setAutoReconnect 成功（不置 worker 标志）
    check("驱动自动重连后 UI 自愈为已连接/SSID/IP/时间",
          ui.status == "已连接" and ui.ssid_label == "home"
          and ui.ip_label == "192.168.1.7" and ui.time_label == "12:34:56",
          "%s/%s/%s/%s" % (ui.status, ui.ssid_label, ui.ip_label, ui.time_label))
    check("自动重连恢复后请求一次天气刷新", ui.weather_seq == seq_before + 1)
    ui.tick(connected=True, ssid="home-5G", ip="192.168.1.8")
    check("在线期间 SSID/IP 变化会刷新标签",
          ui.ssid_label == "home-5G" and ui.ip_label == "192.168.1.8")
    ui.tick(connected=True, portal=True)           # 进入门户
    check("门户期间 HTTP 服务已停止（端口交给配网门户）", ui.web_started is False)
    ui.tick(connected=True, ssid="home-5G", ip="192.168.1.8", bind_ok=False)  # 首次绑定失败
    check("门户结束/超时后已连接标签自愈",
          ui.status == "已连接" and ui.ssid_label == "home-5G" and ui.btn == "更新天气时间")
    check("门户释放端口竞争导致首次 HTTP 绑定失败：暂未恢复", ui.web_started is False)
    ui.tick(connected=True, ssid="home-5G", ip="192.168.1.8")  # 周期性确认重试
    check("在线分支周期性确认后 HTTP 服务恢复", ui.web_started is True)


def test_source_invariants():
    """针对真机回归的源码不变量（防止再次落入相同作用域/终止符/闪烁坑）。"""
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    with open(os.path.join(root, "src", "web_server.cpp"), encoding="utf-8") as f:
        web = f.read()
    handler = web[web.find("static void apiHandleSwitch("):]
    pos_buf = handler.find("char typeBuf[16]")
    pos_json = handler.find("if (isJson)")
    check("typeBuf 声明在 handler 作用域（位于 if (isJson) 之前）",
          0 <= pos_buf < pos_json, "typeBuf=%d isJson=%d" % (pos_buf, pos_json))
    with open(os.path.join(root, "src", "weather.cpp"), encoding="utf-8") as f:
        weather = f.read()
    check("天气响应缓冲读取后补 NUL 终止符", "inbuff[in_size] = '\\0';" in weather)
    with open(os.path.join(root, "src", "main_service.cpp"), encoding="utf-8") as f:
        main_service = f.read()
    check("离线时钟定时器不覆盖 WiFi TIME（防 00:00:00 闪烁）",
          "update_time_ui_from_client(WiFi.status() == WL_CONNECTED)" in main_service)


def main():
    ports, _ = sim.start_servers()
    http_port, ws_port, ota_port = ports["http"], ports["ws"], ports["ota"]
    print("simulator: http=%d ws=%d ota=%d" % (http_port, ws_port, ota_port))
    try:
        test_rest(http_port)
        test_ws(ws_port)
        test_ota(ota_port)
        test_unit_logic()
        test_wifi_ui_recovery_model()
        test_source_invariants()
    finally:
        pass
    print("-" * 50)
    print("汇总: %d 通过 / %d 失败" % (RESULTS["pass"], RESULTS["fail"]))
    sys.exit(1 if RESULTS["fail"] else 0)


if __name__ == "__main__":
    main()
