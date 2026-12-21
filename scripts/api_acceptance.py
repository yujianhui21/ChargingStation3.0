#!/usr/bin/env python3
# -*- coding: utf-8 -*-
#
# api_acceptance.py - REST /api/* 验收脚本（契约: docs/api.md v1.0）
#
# 固件烧录后运行本脚本，按 Eng Review 测试计划顺序验收 5 个 REST 端点、
# 限流与错误信封。纯标准库，无第三方依赖。
#
# 用法:
#   python scripts/api_acceptance.py <设备IP> [选项]
#
# 选项:
#   --skip-reboot     跳过 POST /api/reboot（重启会使服务中断 ~2s）
#   --with-reset      追加 POST /api/reset（破坏性！擦全部 NVS 并自动进配网，
#                     执行后脚本即停止，需人工重配网）
#   --reboot-timeout N 重启后等待恢复的秒数上限（默认 60）
#
# 测试顺序（对应测试计划）:
#   读端点 → 12 组写读闭环(恢复原状) → 错误路径 → 混沌(限流风暴) → reboot → reset(最后)
#
# 退出码: 0=全部通过; 1=存在失败; 2=设备不可达
#
import argparse
import http.client as http_client
import json
import sys
import time
import urllib.error
import urllib.request

FORM_CT = "application/x-www-form-urlencoded"
JSON_CT = "application/json"

SWITCH_KEYS = ["typeC32", "typeC1", "usbA", "fan", "fanTemp", "chargeLed"]
WRITE_SPACING = 0.25   # 有意写之间的间隔(秒)，保持低于 5/s 写限流
WINDOW_RESET = 1.2     # 限流 1s 窗口复位等待(秒)


class DeviceOffline(Exception):
    """设备不可达（连接失败/超时/响应中途断线）"""
    pass


def http(method, ip, path, body=None, content_type=None, timeout=5):
    """发起请求，返回 (status_code, parsed_json_or_None, raw_text, headers_dict)。"""
    url = "http://%s%s" % (ip, path)
    req = urllib.request.Request(url, data=body, method=method)
    if content_type:
        req.add_header("Content-Type", content_type)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            raw = resp.read().decode("utf-8", "replace")
            hdrs = {k.lower(): v for k, v in resp.headers.items()}
            code = getattr(resp, "status", None) or resp.code
    except urllib.error.HTTPError as e:
        raw = e.read().decode("utf-8", "replace")
        hdrs = {k.lower(): v for k, v in e.headers.items()}
        code = e.code
    except (urllib.error.URLError, OSError, http_client.HTTPException) as e:
        raise DeviceOffline("%s %s: %s" % (method, path, e))
    obj = None
    try:
        obj = json.loads(raw)
    except (ValueError, TypeError):
        pass
    return code, obj, raw, hdrs


class Runner:
    def __init__(self, args):
        self.args = args
        self.initial = None   # 测试前开关状态（收尾恢复用）
        self.n_pass = 0
        self.n_fail = 0
        self.n_done = 0

    def record(self, name, passed, detail=""):
        self.n_done += 1
        line = "[%02d] %s  %s" % (self.n_done, "PASS" if passed else "FAIL", name)
        if detail and not passed:
            line += "  -> " + detail
        print(line)
        if passed:
            self.n_pass += 1
        else:
            self.n_fail += 1
        return passed

    # ===== Phase A: 读端点 =====
    def t_status_basic(self):
        code, obj, raw, _ = http("GET", self.args.ip, "/api/status")
        if code != 200 or not isinstance(obj, dict):
            return self.record("GET /api/status -> 200", False,
                               "code=%s body=%s" % (code, raw[:80]))
        return self.record("GET /api/status -> 200", True)

    def t_status_fields(self):
        code, obj, raw, _ = http("GET", self.args.ip, "/api/status")
        if code != 200 or not isinstance(obj, dict):
            return self.record("status 字段完整", False, "无法读取 status (code=%s)" % code)
        problems = []
        sw = obj.get("switches")
        if not isinstance(sw, dict):
            problems.append("switches 缺失或非对象")
        else:
            for k in SWITCH_KEYS:
                if not isinstance(sw.get(k), bool):
                    problems.append("switches.%s 非布尔" % k)
        for k in ("powerW", "temperatureC"):
            if not isinstance(obj.get(k), (int, float)):
                problems.append("%s 非数值" % k)
        if not isinstance(obj.get("ready"), bool):
            problems.append("ready 非布尔")
        for k in ("mainPower", "group1", "group2", "group3", "usbA4", "usbA5", "systemTemp"):
            if k not in obj:
                problems.append("超集字段 %s 缺失" % k)
        # 同源交叉核对: powerW 应等于 mainPower.power
        mp = obj.get("mainPower")
        if isinstance(mp, dict) and isinstance(obj.get("powerW"), (int, float)):
            if abs(mp.get("power", 0) - obj["powerW"]) > 0.01:
                problems.append("powerW 与 mainPower.power 不一致")
        if isinstance(sw, dict):
            self.initial = sw
        self.record("status 字段完整 (6 开关 + powerW/temperatureC/ready + 超集)",
                    not problems, "; ".join(problems))

    def t_info(self):
        code, obj, raw, _ = http("GET", self.args.ip, "/api/info")
        if code != 200 or not isinstance(obj, dict):
            return self.record("GET /api/info -> 200 + 身份字段", False, "code=%s" % code)
        problems = []
        for k in ("name", "model", "deviceType", "fw", "mac", "contract"):
            if not obj.get(k):
                problems.append("%s 缺失/空" % k)
        if obj.get("contract") != "1.0":
            problems.append("contract != 1.0 (实际 %s)" % obj.get("contract"))
        ports = obj.get("ports")
        if not isinstance(ports, dict):
            problems.append("ports 缺失")
        else:
            for k in SWITCH_KEYS:
                if k not in ports:
                    problems.append("ports.%s 缺失" % k)
        self.record("GET /api/info -> 200 + name/model/fw/mac/contract/ports",
                    not problems, "; ".join(problems))

    def t_index(self):
        code, obj, raw, _ = http("GET", self.args.ip, "/api")
        if code != 200 or not isinstance(obj, dict):
            return self.record("GET /api 路由索引", False, "code=%s" % code)
        eps = obj.get("endpoints")
        ok = isinstance(eps, list) and len(eps) == 5
        self.record("GET /api 路由索引 (5 端点)", ok, "endpoints 数量=%s" %
                    (len(eps) if isinstance(eps, list) else eps))

    # ===== Phase B: 写读闭环 =====
    def t_roundtrip(self):
        if not self.initial:
            return self.record("12 组写读闭环 (form)", False, "初始状态不可读")
        problems = []
        for key in SWITCH_KEYS:
            for state in (True, False):
                time.sleep(WRITE_SPACING)
                code, obj, raw, _ = http(
                    "POST", self.args.ip, "/api/switch",
                    body=("type=%s&state=%d" % (key, int(state))).encode(),
                    content_type=FORM_CT)
                ok = (code == 200 and isinstance(obj, dict)
                      and obj.get("switches", {}).get(key) == state)
                if not ok:
                    problems.append("%s=%s -> %s %s" % (key, state, code, raw[:50]))
        # 读回交叉核对: 此刻 6 键应全为 false
        time.sleep(WRITE_SPACING)
        code, obj, _, _ = http("GET", self.args.ip, "/api/status")
        if code == 200 and isinstance(obj, dict):
            for k in SWITCH_KEYS:
                if obj.get("switches", {}).get(k) is not False:
                    problems.append("读回 %s != false" % k)
        # 恢复测试前状态（保持用户原有配置，写入会 NVS 持久化）
        restored = []
        for key in SWITCH_KEYS:
            if self.initial.get(key):
                time.sleep(WRITE_SPACING)
                http("POST", self.args.ip, "/api/switch",
                     body=("type=%s&state=1" % key).encode(), content_type=FORM_CT)
                restored.append(key)
        if restored:
            print("      · 已恢复初始状态: %s" % ", ".join(restored))
        self.record("12 组写读闭环 (form, 200 体 = 最新开关状态) + 读回核对",
                    not problems, "; ".join(problems[:4]))

    def t_json_body(self):
        problems = []
        for payload, expected in (({"type": "fan", "state": True}, True),
                                  ({"type": "fan", "state": False}, False)):
            time.sleep(WRITE_SPACING)
            code, obj, raw, _ = http(
                "POST", self.args.ip, "/api/switch",
                body=json.dumps(payload).encode(), content_type=JSON_CT)
            ok = (code == 200 and isinstance(obj, dict)
                  and obj.get("switches", {}).get("fan") == expected)
            if not ok:
                problems.append("json %s -> %s %s" % (payload, code, raw[:50]))
        self.record("JSON 格式写 (application/json body)", not problems, "; ".join(problems))

    # ===== Phase C: 错误路径 =====
    def t_missing_type(self):
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch",
                                 body=b"state=1", content_type=FORM_CT)
        err = obj.get("error", {}) if isinstance(obj, dict) else {}
        ok = (code == 400 and err.get("code") == "missing_param"
              and err.get("param") == "type")
        self.record("缺 type -> 400 missing_param", ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_missing_state(self):
        time.sleep(WRITE_SPACING)
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch",
                                 body=b"type=fan", content_type=FORM_CT)
        err = obj.get("error", {}) if isinstance(obj, dict) else {}
        ok = (code == 400 and err.get("code") == "missing_param"
              and err.get("param") == "state")
        self.record("缺 state -> 400 missing_param", ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_unknown_type(self):
        time.sleep(WRITE_SPACING)
        code0, obj0, _, _ = http("GET", self.args.ip, "/api/status")
        before = obj0.get("switches", {}).get("typeC1") if code0 == 200 else None
        time.sleep(WRITE_SPACING)
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch",
                                 body=b"type=typeC31&state=1", content_type=FORM_CT)
        err = obj.get("error", {}) if isinstance(obj, dict) else {}
        ok = (code == 400 and err.get("code") == "invalid_type" and "typeC31" in raw)
        detail = "" if ok else ("code=%s body=%s" % (code, raw[:80]))
        # 读回确认状态未变（typo 写不得产生副作用）
        code1, obj1, _, _ = http("GET", self.args.ip, "/api/status")
        after = obj1.get("switches", {}).get("typeC1") if code1 == 200 else None
        if before is not None and after != before:
            ok = False
            detail = "状态被改动: %s -> %s" % (before, after)
        self.record("未知 type=typeC31 (typo 复现) -> 400 invalid_type 且状态不变", ok, detail)

    def t_junk_state(self):
        time.sleep(WRITE_SPACING)
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch",
                                 body=b"type=fanTemp&state=2", content_type=FORM_CT)
        ok = (code == 200 and isinstance(obj, dict)
              and obj.get("switches", {}).get("fanTemp") is False)
        self.record("垃圾 state=2 -> 200 且按关处理 (安全方向)", ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_json_string_state(self):
        # 审查 H2 回归：JSON 字符串 state 不得被当成 true（契约：仅 true/"1" 开）
        time.sleep(WINDOW_RESET)
        code, obj, raw, _ = http(
            "POST", self.args.ip, "/api/switch",
            body=json.dumps({"type": "fanTemp", "state": "false"}).encode(),
            content_type=JSON_CT)
        ok = (code == 200 and isinstance(obj, dict)
              and obj.get("switches", {}).get("fanTemp") is False)
        self.record('JSON state="false" -> 200 且按关处理', ok,
                    "code=%s body=%s" % (code, raw[:80]))
        time.sleep(WRITE_SPACING)
        code, obj, raw, _ = http(
            "POST", self.args.ip, "/api/switch",
            body=json.dumps({"type": "fanTemp", "state": "1"}).encode(),
            content_type=JSON_CT)
        ok = (code == 200 and isinstance(obj, dict)
              and obj.get("switches", {}).get("fanTemp") is True)
        self.record('JSON state="1" -> 200 且按开处理', ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_empty_json_body(self):
        # 审查 H3 回归：空 JSON body 不得重放上一次请求的缓冲内容
        time.sleep(WRITE_SPACING)
        http("POST", self.args.ip, "/api/switch",
             body=json.dumps({"type": "fanTemp", "state": True}).encode(),
             content_type=JSON_CT)
        time.sleep(WRITE_SPACING)
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch",
                                 body=b"", content_type=JSON_CT)
        err = obj.get("error", {}) if isinstance(obj, dict) else {}
        ok = (code == 400 and err.get("code") == "missing_param")
        self.record("空 JSON body -> 400 (不重放上次命令)", ok,
                    "code=%s body=%s" % (code, raw[:80]))
        # 确认 fanTemp 仍为开（空 body 请求未产生副作用）
        time.sleep(WRITE_SPACING)
        code, obj, _, _ = http("GET", self.args.ip, "/api/status")
        ok = ok and (code == 200 and isinstance(obj, dict)
                     and obj.get("switches", {}).get("fanTemp") is True)
        self.record("空 body 后状态未被改动", ok)

    def t_path_subpath(self):
        # 审查 M9 回归：/api 前缀处理器不得吞掉未知子路径
        code, obj, raw, _ = http("GET", self.args.ip, "/api/status/foo")
        err = obj.get("error", {}) if isinstance(obj, dict) else {}
        ok = (code == 404 and err.get("code") == "not_found")
        self.record("GET /api/status/foo -> 404 (精确匹配)", ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_not_found(self):
        code, obj, raw, _ = http("GET", self.args.ip, "/api/xxx")
        err = obj.get("error", {}) if isinstance(obj, dict) else {}
        ok = (code == 404 and err.get("code") == "not_found")
        self.record("未知 /api/xxx -> 404 JSON 信封 (非文本 404)", ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_query_string(self):
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch?type=fan&state=1",
                                 body=b"", content_type=FORM_CT)
        ok = (code == 400 and isinstance(obj, dict)
              and obj.get("error", {}).get("code") == "missing_param")
        self.record("query string 参数 (空 body) -> 400 (仅 form body 有效)", ok,
                    "code=%s body=%s" % (code, raw[:80]))

    def t_bad_json(self):
        time.sleep(WRITE_SPACING)
        code, obj, raw, _ = http("POST", self.args.ip, "/api/switch",
                                 body=b"not-json", content_type=JSON_CT)
        ok = (code == 400 and isinstance(obj, dict)
              and obj.get("error", {}).get("code") == "missing_param")
        self.record("畸形 JSON body -> 400", ok, "code=%s body=%s" % (code, raw[:80]))

    # ===== Phase D: 混沌 / 限流风暴 =====
    def t_write_burst(self):
        time.sleep(WINDOW_RESET)
        codes = []
        retry_after = False
        for i in range(10):
            code, _, _, hdrs = http("POST", self.args.ip, "/api/switch",
                                    body=b"type=fan&state=0", content_type=FORM_CT)
            codes.append(code)
            if code == 429 and hdrs.get("retry-after") == "1":
                retry_after = True
        ok = (429 in codes) and (200 in codes) and retry_after
        self.record("写风暴 10 连发 -> 出现 429 + Retry-After:1 且有放行", ok,
                    "codes=%s" % codes)

    def t_read_burst(self):
        codes = []
        for i in range(15):
            code, _, _, _ = http("GET", self.args.ip, "/api/status")
            codes.append(code)
        ok = (429 in codes) and (200 in codes)
        self.record("读风暴 15 连发 -> 出现 429 且有放行", ok, "codes=%s" % codes)

    def restore_switches(self):
        """风暴/JSON 测试后把 6 键恢复到测试前状态"""
        if not self.initial:
            return
        time.sleep(WINDOW_RESET)
        code, obj, _, _ = http("GET", self.args.ip, "/api/status")
        if code != 200 or not isinstance(obj, dict):
            return
        cur = obj.get("switches", {})
        restored = []
        for key in SWITCH_KEYS:
            if bool(cur.get(key)) != bool(self.initial.get(key)):
                time.sleep(WRITE_SPACING)
                http("POST", self.args.ip, "/api/switch",
                     body=("type=%s&state=%d" % (key, int(bool(self.initial.get(key))))).encode(),
                     content_type=FORM_CT)
                restored.append(key)
        if restored:
            print("      · 已恢复被风暴改动的开关: %s" % ", ".join(restored))

    # ===== Phase E: 生命周期 =====
    def t_reboot(self):
        if self.args.skip_reboot:
            print("[%02d] ....  跳过 reboot (--skip-reboot)" % (self.n_done + 1))
            return
        time.sleep(WINDOW_RESET)
        try:
            code, obj, raw, _ = http("POST", self.args.ip, "/api/reboot", body=b"")
        except DeviceOffline as e:
            return self.record("POST /api/reboot -> 200 完整到达", False,
                               "响应中途断线: %s" % e)
        if not (code == 200 and isinstance(obj, dict)
                and obj.get("ok") is True and obj.get("rebooting") is True):
            return self.record("POST /api/reboot -> 200 完整到达", False,
                               "code=%s body=%s" % (code, raw[:80]))
        # 等待设备恢复（启动 + WiFi 回连）
        start = time.time()
        deadline = start + self.args.reboot_timeout
        while time.time() < deadline:
            time.sleep(1)
            try:
                c, o, _, _ = http("GET", self.args.ip, "/api/status", timeout=2)
                if c == 200 and isinstance(o, dict):
                    break
            except DeviceOffline:
                continue
        else:
            return self.record("reboot -> 200 到达；恢复超时", False,
                               "> %ds 未恢复（检查串口/供电）" % self.args.reboot_timeout)
        elapsed = time.time() - start
        try:
            c2, o2, _, _ = http("GET", self.args.ip, "/api/info")
            ok = (c2 == 200 and isinstance(o2, dict))
            detail = "" if ok else "/api/info code=%s" % c2
        except DeviceOffline as e:
            ok = False
            detail = "/api/info 不可达: %s" % e
        self.record("reboot: 200 完整到达 -> %.0fs 后恢复 -> /api/info 200" % elapsed, ok, detail)

    def t_reset(self):
        if not self.args.with_reset:
            print("[%02d] ....  /api/reset 未执行 (加 --with-reset 运行; 破坏性, 放最后做)"
                  % (self.n_done + 1))
            return
        time.sleep(WINDOW_RESET)
        try:
            code, obj, raw, _ = http("POST", self.args.ip, "/api/reset", body=b"")
        except DeviceOffline as e:
            return self.record("POST /api/reset -> 200 完整到达", False,
                               "响应中途断线: %s" % e)
        ok = (code == 200 and isinstance(obj, dict)
              and obj.get("ok") is True and obj.get("resetting") is True)
        self.record("POST /api/reset -> 200 完整到达", ok,
                    "code=%s body=%s" % (code, raw[:80]))
        print("""
    [注意] 出厂重置已触发，后续恢复需人工操作（测试计划 5/6 节）:
      1. 串口应出现: [FACTORY] ...擦除全部 NVS，随后 "无已保存配置，跳过自动连接"
      2. 设备自动进配网: 连接 AP "ChargingStation" (192.168.4.1) 重新配 WiFi
      3. 配网完成后: UDP 9999 重新可发现, GET /api/status 恢复 200
      4. 设置应全回默认: 开关全关, 亮度 128
      5. 混沌项: reset 响应后立即断电 -> 重启后仍应进配网 (pending 标志先落盘)
    脚本到此停止（设备即将离开网络）。
""")


def main():
    ap = argparse.ArgumentParser(
        description="REST /api/* 验收脚本 (契约: docs/api.md v1.0)")
    ap.add_argument("ip", help="设备局域网 IP (UDP 9999 发现或 mDNS charging-station.local)")
    ap.add_argument("--skip-reboot", action="store_true", help="跳过 POST /api/reboot")
    ap.add_argument("--with-reset", action="store_true",
                    help="追加 POST /api/reset (破坏性! 执行后设备进配网, 脚本停止)")
    ap.add_argument("--reboot-timeout", type=int, default=60,
                    help="重启后等待恢复的秒数上限 (默认 60)")
    args = ap.parse_args()

    r = Runner(args)
    print("目标: http://%s   契约: /api v1.0" % args.ip)
    try:
        http("GET", args.ip, "/api/status", timeout=3)
    except DeviceOffline as e:
        print("设备不可达: %s" % e)
        sys.exit(2)

    for fn in (r.t_status_basic, r.t_status_fields, r.t_info, r.t_index,
               r.t_roundtrip, r.t_json_body,
               r.t_missing_type, r.t_missing_state, r.t_unknown_type,
               r.t_junk_state, r.t_json_string_state, r.t_empty_json_body,
               r.t_not_found, r.t_path_subpath, r.t_query_string, r.t_bad_json,
               r.t_write_burst, r.t_read_burst):
        fn()
    r.restore_switches()
    r.t_reboot()
    r.t_reset()

    print("-" * 62)
    print("汇总: %d 通过 / %d 失败" % (r.n_pass, r.n_fail))
    print("""手动验证项 (脚本无法覆盖, 见测试计划工件):
  * 串口日志: [REST] 请求行 / 写开关行 / [FACTORY] 横幅 / 重启横幅
  * 物理输出: 风扇(GPIO47) / Type-C(GPIO15/16) / USB-A(GPIO48) / LED(GPIO42)
  * 断电持久化: 闭环测试后断电重启, 读回开关状态应与断电前一致
  * WS 仪表盘并发: 开着仪表盘 + REST 连发开关 -> 状态收敛无崩溃
  * 启动早期窗口: 上电后立刻读 /api/status -> ready:false (powerW/temperatureC 为种子值)
  * 配网门户窗口: 配网期间 /api/* 离线 (端口 80 被 WiFiManager 门户占用)""")
    sys.exit(1 if r.n_fail else 0)


if __name__ == "__main__":
    main()
