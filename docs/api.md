<!-- /autoplan restore point: /c/Users/yjh/.gstack/projects/yujianhui21-ChargingStation3.0/main-autoplan-restore-20260817-141438.md -->
# 充电站 3.0 · REST 对接契约 v1.0（2026-08-18 审查修订版）

> **本文件是 DevDiscovery 插件与充电站 3.0 固件之间的对接契约（单一事实源）。**
>
> DevDiscovery 侧插件（`plugins/chargingstation/`）前端先行已全部落地：发现（UDP 9999）、
> 6 路开关 toggle、功率/温度状态行、设备信息弹窗、以及下列 REST 端点的 HTTP 调用代码。
>
> 本契约是 2026-08-18 `/autoplan` 全流程审查（CEO/Eng/DX，37 项决策）后的**修订版**：
> 消费规范前置，实现指针降为文末附录；决策记录见文末"审查报告"的审计轨迹。
>
> 插件行为备注：`GET /` 探活判在线；`/api/info` 缺失字段显示 `--`；`GET /api/status`
> 返回 200 即解除 `features.switches` 置灰；写端点只要求成功路径 2xx；错误响应体插件
> 不解析（供人调试）。固件补齐端点后插件零改动自动生效（reboot/reset 仅需删除插件
> `actions()` 里的 `disabled_hint`）。

- **contract**: `1.0`（`/api/info` 与发现响应均携带；仅破坏性变更时 bump）
- **Last-verified firmware rev**: `8bbbdc7`（2026-09-09；**仅当线契约变更时** bump）
- **协议**: HTTP/1.1，端口 80，与既有 Web 页面同源。
- **鉴权**: 可信局域网内**无鉴权**（2026-08-18 明确决策，见"风险声明"）。

## ⚠️ 风险声明（必读）

1. 本 API **无鉴权**：`/api/switch` 直接驱动最高 **240W 物理输出**；`/api/reset` 破坏性（全量 NVS 擦除并重启）；`/api/reboot` 中断服务约 2s。
2. **CSRF 攻击面**：form POST 是 CORS 简单请求（无 preflight），局域网内任意用户打开的网页都能无感触发写端点。
3. 勿将本设备暴露到公网 / 不可信网络。
4. 已内置缓解：写端点限流；所有写操作记录来源 IP + type + state（设备串口日志）；`state` 垃圾输入按"关"处理（安全方向）。

## Quick Start（可直接复制）

```bash
# 1) 发现设备（UDP 9999 广播；响应含 ip/fw/docs）
python -c "import socket; s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.setsockopt(socket.SOL_SOCKET,socket.SO_BROADCAST,1); s.settimeout(3); s.sendto(b'PING',('255.255.255.255',9999)); print(s.recvfrom(1024)[0].decode())"
#    或 mDNS: http://charging-station.local

# 2) 读状态（开关 + 功率/温度 + 分口）
curl -s http://<ip>/api/status

# 3) 设备信息（型号/固件版本/端口名）
curl -s http://<ip>/api/info

# 4) 开风扇（JSON 或 form 均可；响应体 = 最新开关状态）
curl -s -X POST -H 'Content-Type: application/json' -d '{"type":"fan","state":true}' http://<ip>/api/switch
curl -s -X POST -d 'type=fan&state=1' http://<ip>/api/switch

# 5) 重启 / 恢复出厂（破坏性，恢复行为见各端点）
curl -s -X POST http://<ip>/api/reboot
curl -s -X POST http://<ip>/api/reset
```

## 发现与可用性

| 通道 | 行为 | 可用窗口 |
|---|---|---|
| UDP 9999 | 应答任意广播，回复设备 JSON（见下） | **仅 WiFi 连接时** |
| mDNS | `http://charging-station.local` | 仅 WiFi 连接时 |
| HTTP :80 | `/` 仪表盘 + `/api/*` | **配网门户期间离线**（port 80 被 WiFiManager 占用） |

发现响应（`fw/api/docs` 为附加字段，旧版插件忽略）：
```json
{"type":"ChargingStation","name":"多协议桌面充电站3.0","ip":"192.168.1.100","mac":"AA:BB:CC:DD:EE:FF",
 "fw":"3.0.0","api":"http://192.168.1.100/api",
 "docs":"https://github.com/yujianhui21/ChargingStation3.0/blob/main/docs/api.md"}
```

## 端点 1：`GET /api/status`

**用途**：插件 30s 轮询（亦可手动调用）。

**响应** `200 application/json`（超集：插件只读 `switches/powerW/temperatureC`，其余忽略）：
```json
{
  "switches": {"typeC32":true,"typeC1":true,"usbA":true,"fan":true,"fanTemp":true,"chargeLed":true},
  "powerW": 11.6, "temperatureC": 41.2, "ready": true,
  "mainPower": {"voltage":23.1,"current":0.5,"power":11.6},
  "group1": {"voltage":5.0,"current":1.2,"power":6.0},
  "group2": {"voltage":0.0,"current":0.0,"power":0.0},
  "group3": {"voltage":0.0,"current":0.0,"power":0.0},
  "usbA4": {"voltage":5.0}, "usbA5": {"voltage":5.0},
  "systemTemp": 41.2,
  "rssi": -55,
  "ntcFault": false,
  "wifiProvisioned": true
}
```

**字段约定（钉死）**：
- `switches`：6 键，**JSON 布尔**。键名与 WS 推送一致：`typeC32/typeC1/usbA/fan/fanTemp/chargeLed`。
- `powerW`：主输入功率，**瓦特（W）**，`float`。= WS `mainPower.power` 同源（**不是毫瓦**）。
- `temperatureC`：系统温度，**摄氏度（°C）**，`float`。= WS `systemTemp` 同源。
- `ready`：传感器首次采样后为 `true`。**启动早期 `powerW:0` / `temperatureC:25.0` 是种子值而非实测**，客户端在 `ready:false` 时应显示 `--`。
- `rssi`：WiFi 信号强度，**dBm**（负整数，如 `-55`，越接近 0 越强），`int`。仅设备已连接 WiFi 时存在，未连接时**省略**（客户端缺失应显示 `--`）。与 WS 传感器帧同源。
- `ntcFault`：NTC 温度采样故障标志，`bool`。`true` 时 `temperatureC`/`systemTemp` 不可信（传感器开路/短路等），固件已按安全档处理风扇；客户端应显示温度异常。附加字段，缺失按 `false` 处理。
- `wifiProvisioned`：项目自身的 WiFi 配置（启动时从 NVS 加载或门户保存后的 RAM 值）是否非空，`bool`（诊断用附加字段）。`false` 表示重启后可能只能依赖 ESP32 驱动凭据自动回连，进入配网门户后可能丢失。
- 其余字段与 WS 传感器帧同构（group 编号反转映射见附录现状注记）。勿用 `total_power`/`temperature` 类扁平幽灵键。
- 值语义：传感器值为设备侧 100/200ms 定时器缓存，本端点直接读缓存（无新增 I2C 事务）。

## 端点 2：`GET /api/info`

**响应** `200 application/json`：
```json
{
  "name":"多协议桌面充电站3.0","model":"CS-3.0","deviceType":"充电站",
  "fw":"3.0.0","contract":"1.0","mac":"AA:BB:CC:DD:EE:FF",
  "ports":{
    "typeC32":{"name":"USB-C 3.2 (20W) 输出"},
    "typeC1":{"name":"USB-C 1 输出"},
    "usbA":{"name":"USB-A 5V 输出","sensors":["usbA4","usbA5"]},
    "fan":{"name":"散热风扇"},
    "fanTemp":{"name":"风扇温控"},
    "chargeLed":{"name":"充电指示灯"}
  },
  "powerW":11.6,"temperatureC":41.2,
  "rssi":-55
}
```

- **必填**：`name/model/deviceType/fw/mac/contract`——客户端可对其做断言（尤其 `fw`，取自固件 `FIRMWARE_VERSION` 宏，**不得硬编码**）。
- **可选**：`ports/powerW/temperatureC/rssi`（插件对缺失字段显示 `--`）。
- `rssi`：WiFi 信号强度，dBm（负整数）；仅 WiFi 已连接时存在（语义同 /api/status）。
- `usbA` 开关 ↔ `usbA4/usbA5` 传感器 ↔ 物理口的对应关系由 `ports` 声明，消除三套命名歧义。

## 端点 3：`POST /api/switch`

**用途**：6 路开关 toggle，每路独立提交。

**请求**（两种格式均可，按 `Content-Type` 分支解析）：
```
application/json:          {"type":"fan","state":true}
x-www-form-urlencoded:     type=fan&state=1
```
- `type`：6 键之一；**必须命中白名单**，否则 400（typo 不可见是最坏失败类，本固件已有 `typeC31` typo 活例）。
- `state`：`true`/`"1"` → 开；`false`/`"0"`/其余 → **关**（垃圾输入走安全方向）。

**响应**：
- `200 OK` + 响应体为本次请求后的 `switches` 对象（响应体反映请求值；实际 GPIO/LVGL/NVS 副作用由主循环命令队列在下一轮 loop 执行，完成后向所有 WebSocket 客户端广播；通常**无需二次读回轮询**）：
  `{"switches":{"typeC32":true,"typeC1":true,"usbA":true,"fan":true,"fanTemp":true,"chargeLed":true}}`
- `400` + 错误信封（缺参 / 未知 type）
- `429` + 错误信封（限流）

**失败矩阵**：
| 条件 | 状态码 | code |
|---|---|---|
| 缺 `type` 或 `state` | 400 | `missing_param` |
| `type` 不在 6 键白名单（含 typo） | 400 | `invalid_type` |
| 超限流 | 429 | `rate_limited` |
| 成功 | 200 | — |

## 端点 4：`POST /api/reboot`

**请求**：无参数。
**响应**：`200` `{"ok":true,"rebooting":true}`（响应**保证完整到达**客户端后设备才重启）。
**行为**：约 2s 后设备重启；开关状态从 NVS 恢复；重启完成后 `/api/*` 恢复。

## 端点 5：`POST /api/reset`（破坏性）

**请求**：无参数。
**响应**：`200` `{"ok":true,"resetting":true}`（响应保证到达）。
**行为（完整生命周期）**：
1. 设备落盘 `factory_reset_pending` 标志，约 2s 后重启；
2. 启动时检测标志 → 擦除全部 NVS → 清标志 → **自动进入配网门户**（AP `ChargingStation`）；
3. 物理输出全关（掉电）；所有设置回默认（开关全关、亮度 128 等）；
4. 门户期间 `/api/*` 离线（见"发现与可用性"）；经门户重新配网后全部端点恢复。

**擦除的 NVS 命名空间（枚举）**：
| 命名空间 | 内容 |
|---|---|
| `setting` | 开关状态、亮度、ADC 校准、天气/时间配置、**项目侧 WiFi 凭据** |
| `storage` | ESP32 核心 WiFi 凭据 |
| WiFiManager | 配网缓存 |
| `ota` | OTA 断点续传进度（丢失无影响） |

> 与既有 `wifireset()`（`wifi_service.cpp:263`，仅清 WiFi 凭据并重启、**非**出厂重置）的区别：本端点擦除**全部** NVS。

## 错误约定

统一信封（所有错误响应体）：
```json
{"error":{"code":"invalid_type","message":"unknown switch type 'typeC31'; valid: typeC32,typeC1,usbA,fan,fanTemp,chargeLed","param":"type","doc":"https://github.com/yujianhui21/ChargingStation3.0/blob/main/docs/api.md"}}
```
- `code`：英文 snake_case，客户端可对其分支；`message`：英文短句（供人调试）；`param`：相关字段名；`doc`：可解析的文档 URL。
- code 枚举：`missing_param` / `invalid_type` / `rate_limited` / `not_found`。
- 未知 `/api/*` → `404` + JSON 信封（**非**框架默认文本 404）。
- `GET /api` → `200` 路由索引（5 端点 + 方法 + 一句话描述）。

## 限流

Per 源 IP：写端点（`/api/switch|reboot|reset`）≤ **5 次/s**，读端点（`/api/status|info`）≤ **10 次/s**；超限 `429` + `Retry-After: 1`。插件 30s 轮询远低于限额。

## 兼容策略

- **只增不改**：新增字段不 bump 版本；改既有字段语义 / 改名 / 改状态码 = **破坏性变更**。
- 改名保留旧键一个版本（deprecation echo），并在变更日志声明退役时间。
- 破坏性变更 bump `contract` 版本（`/api/info` 与发现响应均携带）。
- `Last-verified firmware rev` 仅在**线契约变更**时 bump（固件普通改动不 bump）。

## 变更日志

- **1.0**（2026-12-22）：`/api/status` 新增附加诊断字段 `wifiProvisioned`；修复门户/自动重连后 HTTP 80 未恢复（`web_server_start` 漏调用及端口释放竞争重试），修复断线恢复后的 WiFi 页陈旧标签与 TIME。
- **1.0**（2026-12-21，fix/audit-defects 分支）：缺陷修复批次。`/api/status` 新增附加字段 `ntcFault`（只增不改，contract 保持 1.0）；`/api/switch` JSON `state` 改为类型安全解析（仅 `true`/`"1"` 开，字符串 `"false"`/`"0"`/其余按关）；空 JSON body 返回 400（不再重放上次请求缓冲）；各端点路径精确匹配（未知 `GET /api/*` 返回 404 而非 200 索引）；REST/WS 开关写入统一经命令队列由主循环执行并向所有 WS 客户端广播；响应体改为逐请求独立所有权；WebSocket 开关/配置写入迁入命令队列（T-002 落地）；OTA 增加 MD5 校验与续传进度分区绑定；恢复出厂擦除后重新初始化 NVS；NTC 故障检测；Web 仪表盘初始化顺序与暗色模式重复绑定修复。
- **1.0**（2026-09-09）：`/api/status` 与 `/api/info` 新增 `rssi`（WiFi 信号强度，dBm 负整数，仅已连接 WiFi 时存在，缺失显示 `--`），WS 传感器帧相应携带 `rssi`；Web 仪表盘顶栏实时显示信号强度（按 -60/-75dBm 分档着色）。只增不改，`contract` 保持 `1.0`。
- **1.0**（2026-08-18）：/autoplan 审查修订版。新增：`/api/status` 超集 + `ready`、`/api/info` `ports`/`contract`、发现响应 `api/docs/fw`、`GET /api` 索引、JSON 404、统一错误信封、限流（5/10 次/s）、`/api/switch` 双格式（JSON/form）与 200+状态语义、`/api/reboot` 200+JSON（弃 302）、`/api/reset` pending 标志 + 自动配网恢复路径、风险声明（无鉴权决策 + CSRF 攻击面）。
- （pre-1.0）2026-08-03 初稿：插件对接契约，5 端点，202 读回语义，安全注记为"建议"式——已被本修订版取代。

## 附录：固件实现指针（供固件实现者）

- **路由注册**：`web_server.cpp::setupWebServer()` 内、`server.begin()` 之前（现状仅 `GET /`）；同时注册 `server.onNotFound` 返回 JSON 404。
- **开关 JSON 共享**：抽 `buildSwitchesJson(JsonObject&)`。现状 6 键 if/else 已有 3 份副本（`toggleSwitch`/`setSwitch`/`handleWebSocketMessage`，web_server.cpp:1648/1673/1739）；`sendSwitchStates`（:1593）内部构造并直接发送、无返回值，不可"直接复用"。
- **任务安全（关键）**：ESPAsyncWebServer 的 handler 跑在 LwIP/tcpip 任务；`setSwitch` → `setTypeXOutput()` 触碰 LVGL（12 处 `lv_obj_*` 调用）与共享 `Preferences flash`（flash.cpp:3）。REST 写请求**不得直调 setSwitch**——入队，`loop()`（Arduino 任务）消费执行。既有 WS handler 有同款隐患（迁移推迟 TODOS.md）。
- **堆安全**：`/api/status` 响应体序列化到静态 `char[256]` 缓冲 + 定容 `JsonDocument`；勿走堆 `String`（本设备有 49KB 页面堆拷贝 OOM 重启前科，见 commit c3e8165 与 `GET /` handler 注释；新响应勿踩 String 重载陷阱）。
- **版本**：新增 `FIRMWARE_VERSION` 宏（`variables.h` 单一定义——`web_server.cpp` 刻意不 include `main.h`（HTTP 枚举冲突）；src/ 原无任何版本来源）；`/api/info` 与发现响应使用。
- **reboot/reset**：响应先行 → `delay(300)` 让 LwIP flush → `ESP.restart()`；reset 的 `nvs_flash_erase()` 在**启动路径**执行（loop 任务、网络启动前），不在请求上下文执行（活 WiFi 栈 + 打开的 Preferences 句柄下擦 NVS 是 UB）。
- **限流**：~20 行 per-IP 计数器（ESPAsyncWebServer 无内置）。
- **日志**：每条 REST 请求一行串口日志（method+uri+clientIP）；写操作另记 type+state。
- **顺带修复既有 bug**：`lvgl_event.cpp:32` `setSwitch("typeC31", false)` → `"typeC1"`（typo：关屏分支不更新 `USBC1_Switch` 全局量、不触发 WS 广播，Web/插件状态漂移）。
- **现状更正**：① `wifireset()` 在 `wifi_service.cpp:263`（初稿误写 web_server.cpp）；② `GET /` 用 PROGMEM 流式重载 `(const uint8_t*, len)`（非 String 重载）；③ WS 传感器帧的 `time` 字段是 `millis()` 运行时长 MM:SS，**不是墙钟**；④ UDP 9999 仅 WiFi 连接时活跃（discovery.cpp:14-18）；⑤ 设备已经 mDNS 广播 `charging-station.local:80`（mdns_service.cpp）。

---

# /autoplan 审查报告（2026-08-17）

> 本节由 `/autoplan` 全流程审查（CEO → Eng → DX）生成并追加。
> 恢复点：`~/.gstack/projects/yujianhui21-ChargingStation3.0/main-autoplan-restore-20260817-141438.md`
> Codex CLI 未安装：所有双声评审仅 Claude 子代理单声，标记 `[subagent-only]`。

## Phase 1: CEO Review（策略与范围）

**模式：SELECTIVE EXPANSION（自动判定）** — 既有系统的功能增强，守住契约基线并逐项呈报扩展机会。

### 0A 前提核查（Premise Gate 素材）

| # | 前提 | 状态 | 验证结果 |
|---|------|------|----------|
| P1 | DevDiscovery 纯 HTTP、无 WebSocket 依赖 | **断言**（无法在本仓库验证，插件在另一仓库） | 接受为真；若插件框架其实支持 WS，REST 是为一项未经审视的约束付的税（见 0C-bis） |
| P2 | 局域网可信、无鉴权 | 显式前提（安全注记把 token 列为"建议"） | 注意：设备**现有**面更宽——WS 控制、OTA 3232（无密码）、UDP 9999 应答任意广播。无鉴权 REST 与既有威胁模型一致，不是新增异常 |
| P3 | 全部复用既有函数，不重写逻辑 | **部分为假** | 开关读写/传感器读数复用成立（`setSwitch` web_server.cpp:1673、`ina219_get_power()` ina219.cpp:26、`adc_get_temperature()` adc.cpp:98、6 个全局量 variables.h:10-20）。但 `/api/info` 的 `fw` 字段**无任何版本来源**（src/ 内无 FIRMWARE_VERSION，已 grep 确认）；`/api/reset` 的全量 NVS 重置也是全新逻辑 |
| P4 | 插件 30s 轮询足够 | 断言 | 接受；设备侧 100ms 定时器已缓存传感器值，30s 拉取零压力 |
| P5 | 插件优雅降级，端点可增量落地 | 断言（插件侧）+ 固件侧成立 | 固件侧降级路径存在（`GET /` 探活）。插件侧无法本仓库验证 |
| P6 | `wifireset()` 仅重置 WiFi | **行为为真，位置错** | 实际在 `wifi_service.cpp:263`（非 web_server.cpp）：`wm.resetSettings()` + `delete_wifi_config()` + restart |

### 0B 既有代码杠杆（What already exists）

| 子问题 | 既有代码 | 复用方式 |
|---|---|---|
| 读 6 路开关状态 | 6 个全局 bool（variables.h:10-20）+ `sendSwitchStates` 的 6 键映射（web_server.cpp:1593） | 抽出共享 builder（见决策 #8） |
| 读主功率/系统温度 | `ina219_get_power()` / `adc_get_temperature()` | 直接调用 |
| 读分口功率（扩展项） | `ina3221_get_voltage/current/power(group)`（web_server.cpp:1865-1867 已在用） | 直接调用 |
| 写开关 | `setSwitch(type, state)` web_server.cpp:1673（6 键白名单 if/else，未知键 no-op，已含 GPIO+LVGL+NVS+WS 广播） | 经命令队列调用（见决策 #7） |
| 重启 | `ESP.restart()` | 直接调用（响应先发） |
| 出厂重置 | **无既有函数**；`wifireset()` 仅清 WiFi | 新写小函数：pending 标志 + `nvs_flash_erase()` + restart |
| JSON 响应 | ESPAsyncWebServer 已运行（port 80），`setupWebServer()` 目前只有 `/` 一条路由（web_server.cpp:1817） | 在 `server.begin()` 前加 5 条路由 |

### 0C 梦想状态

```
CURRENT:  WS-only 控制/遥测；DevDiscovery 能发现设备，但 6 路开关置灰、功率/温度 --
    ──▶ THIS PLAN:  REST 全量对等（读状态 + 写开关 + 设备生命周期）→
               DevDiscovery 成为第二全保真控制面；/api/* 成为规范化控制 API 的起点
    ──▶ 12-MONTH IDEAL:  单一 /api/* 契约被所有客户端使用（内置 Web 仪表盘、
               DevDiscovery、未来手机 App）；mDNS TXT 携带版本/能力元数据；
               写端点带 per-device token；按口功率/历史可查
```

**Delta：** 本计划朝理想状态前进（创建 /api/* 面），但只在该面是**超集**时才成立——最小三字段版会在第一次想要按口功率时逼我们重切契约（见决策 #3）。

### 0C-bis 实现方案（必选其一）

```
APPROACH A: 最小契约（3 端点）
  Summary: 只实现 /api/status（最小 3 字段）+ /api/info + /api/switch；reboot/reset 推迟（插件已降级）。
  Effort: S    Risk: Low
  Pros:  最快；插件核心价值（开关+读数）全部解锁
  Cons:  契约留"待开发"尾巴；reset/reboot 按钮永远置灰；安全注记悬空
  Reuses: setSwitch / 传感器 getter

APPROACH B: 契约原样（5 端点，本文档现状）★ 推荐
  Summary: 5 端点全落地，实现指针照文档；外加本审查修正的语义（200+状态、版本常量、
           reset 恢复路径、任务安全、限流）。
  Effort: S（CC ~30min / 人 ~1天）    Risk: Low
  Pros:  reboot/reset 各 ~10 行；安全注记从"建议"变"已落实"；一次做完不留尾巴
  Cons:  比 A 多 2 个破坏性端点（但都有恢复路径后风险可控）
  Reuses: 同 A + ESP.restart / nvs_flash_erase

APPROACH C: 理想架构（B + 鉴权 + mDNS TXT + WS 迁移）
  Summary: B 全部 + /api/switch|reboot|reset 强制 X-Device-Token + mDNS TXT 版本/能力 +
           内置 Web 仪表盘从 WS 控制迁移到 /api/*。
  Effort: M    Risk: Med
  Pros:  一步到位解决安全；TXT 给版本一个诚实来源
  Cons:  token 强制**要求插件改动**，直接违背"插件零改动"前提（插件是否发 header 本仓库无法验证）；
         Web 仪表盘迁移是独立项目，不该混进本契约
```

**推荐 B**（P3 务实 + P2 烧湖：reboot/reset 在爆炸半径内且 <1 天 CC）。C 的 token 项因跨仓库耦合呈报为**品味决策**（决策 #15）；TXT 与 WS 迁移推迟 TODOS.md（决策 #11/#12）。

### 0D SELECTIVE 范围分析

**复杂度检查：** 触及 1 个源文件（web_server.cpp）+ 1 个宏（main.h）+ 1 行修复（lvgl_event.cpp:32）。远低于 8 文件/2 新服务阈值，无复杂度气味。

**Cherry-pick 扫描（逐项自动判定，详见审计轨迹）：** 超集 status、FIRMWARE_VERSION、reset 恢复路径、reboot 延迟、命令队列、共享 JSON builder、限流、typo 修复 → 批准；mDNS TXT、WS 迁移、token 强制 → 推迟/呈报。

### 0E 时间线拷问

- **HOUR 1（地基）：** 实现者需要知道——路由注册在 `setupWebServer()` 的 `server.begin()` 之前；全局量在 variables.h；ArduinoJson 7 的 `JsonDocument` 模式（参考 sendSensorData web_server.cpp:1842）。
- **HOUR 2-3（核心）：** `/api/switch` 缺参行为必须钉死（原稿"202（或 400）"是两可契约）→ 已决：400+JSON 错误体（决策 #2）。
- **HOUR 4-5（集成）：** `/api/reset` 擦除后启动路径会走 `wificonnect()` 的"无已保存配置，跳过"分支（wifi_service.cpp:235-239）且 `wificonfig_flag` 默认 false → 设备对 DevDiscovery 隐身。必须加 pending 标志自动进配网（决策 #5），否则"恢复出厂"按钮实际是"把设备藏起来"。
- **HOUR 6+（验证）：** 原文档**没有任何验证命令** → 补 curl 验证清单（决策 #16）。

### Section 1: 架构

```
DevDiscovery（HTTP 客户端，纯轮询）
      │  /api/status  /api/info  /api/switch  /api/reboot  /api/reset
      ▼
ESPAsyncWebServer :80（既有，setupWebServer web_server.cpp:1817）
      ├──▶ /            → index_html（PROGMEM 流式）
      ├──▶ /api/status  → buildSwitchesJson()（新抽）+ ina219_get_power()
      │                   + adc_get_temperature() + ina3221 分口（超集）
      ├──▶ /api/info    → FIRMWARE_VERSION（新宏）+ WiFi.macAddress()
      ├──▶ /api/switch  → 命令队列 ──loop()──▶ setSwitch()（web_server.cpp:1673）
      │                                   → setTypeXOutput() → GPIO+LVGL+NVS+WS 广播
      ├──▶ /api/reboot  → 302 → delay(300) → ESP.restart()
      └──▶ /api/reset   → 写 factory_reset_pending → 200 → delay(300)
                                   → ESP.restart() → 启动检测标志
                                   → nvs_flash_erase() → wificonfig_flag=true（自动配网）

  并行既有通道（本计划不改动）：WS /ws（控制+遥测 100ms）、UDP 9999（发现，仅 WiFi 连接时）、
  mDNS charging-station.local:80、OTA TCP 3232
```

**发现：**
- **1-1（HIGH）任务上下文**：ESPAsyncWebServer 的 handler 跑在 LwIP 任务，不在 Arduino loop 任务。原稿片段让 REST handler 直接调 `setSwitch()` → LVGL 对象操作 + Preferences 写在 LwIP 任务执行。既有 WS handler 已有此隐患（`onEvent`→`handleWebSocketMessage` 同上下文，预存在问题），新端点不应照抄。→ 决策 #7（命令队列）；WS 迁移推迟（决策 #12）。
- **1-2（MEDIUM）mDNS 已被契约忽略**：设备已广播 `charging-station.local:80`（mdns_service.cpp），UDP 9999 又只在 WiFi 连接时存活（discovery.cpp:14-18）。作为"单一事实源"的契约应把这两条依赖写进现状节。→ 已写入修订要求（决策 #16 的一部分）。
- **1-3 耦合/回滚**：5 条路由纯增量、零新模块，耦合仅新增"web_server.cpp ↔ 全局量"（既有模式）。回滚 = 回刷旧固件，插件自动降级（既有行为），安全。

### Section 2: 错误与救援图

| 代码路径 | 可能失败 | 救援？ | 救援动作 | 用户看到 |
|---|---|---|---|---|
| GET /api/status | 传感器未就绪（启动早期） | 无需 | 返回缓存全局值（100ms 定时器填充，启动前为 0） | 0/`--`，无错误 |
| GET /api/info | 无 | 无需 | — | 200 |
| POST /api/switch 缺 type/state | 参数缺失 | **Y（决策 #2）** | 400 + `{"error":"missing param: type"}` | 明确 400 |
| POST /api/switch 未知 type | 白名单未命中 | **Y（决策 #2）** | 400 + `{"error":"unknown type"}`（原稿：no-op 202 ← 会让 typo 不可见，`lvgl_event.cpp:32` 的 `typeC31` 就是活例子） | 明确 400 |
| POST /api/switch 执行中 | NVS 写失败（Preferences 返回 false，`setSwitch` 未检查） | N ← **GAP** | setter 已有 Serial 日志；NVS 失败无告警（嵌入式可接受，记录为已知限制） | 状态可能回读不一致，串口可见 |
| POST /api/reboot | 302 未上线路径就重启 | **Y（决策 #6）** | 响应后 delay(300) 再 restart | 插件看到 302 |
| POST /api/reset | 带打开的 Preferences 句柄调 nvs_flash_erase（ESP-IDF UB）；擦后设备不可达 | **Y（决策 #5）** | pending 标志先落盘 → 擦除 → 启动自动进配网 | 设备重启后进 WiFiManager 门户 |
| 任意 /api/* 限流触发 | 超频 | **Y（决策 #9）** | 429 | 明确 429 |
| 未知 /api/xxx | 路由未注册 | Y（框架默认） | 404 | 404 |

**CRITICAL GAP：0**（原稿隐含 3 个——未知 type 的 202 no-op、reset 后不可达、reboot 响应丢失——全部已由决策 #2/#5/#6 关闭）。

### Section 3: 安全与威胁模型

| 威胁 | 可能性 | 影响 | 原稿缓解 | 判定 |
|---|---|---|---|---|
| 局域网任意主机 POST 240W 输出/重启/出厂重置 | 中（访客 WiFi、被控 IoT 设备） | 高（物理输出、数据抹除、服务中断） | 仅"建议"（X-Device-Token/IP 白名单） | **HIGH，未缓解** → 决策 #15 呈报（品味决策：设备既有面已全裸——WS/OTA/UDP，token 强制又要求插件改动，跨仓库无法验证） |
| 参数注入/反射 | 低 | 低 | `type` 走 setSwitch 白名单 if/else，未知 no-op；JSON 固定键构造 | OK（决策 #2 后未知 type 变 400，更干净） |
| `state` 垃圾输入 | 低 | 低 | `value()=="1"` → true，其余 → false | OK：垃圾输入方向为"关"，对 240W 负载是安全方向（决策 #13） |
| /api/reset 误触发 | 中 | 高 | "建议"要求来源为已知管理机 | 与 #15 同题；决策 #5 的自动配网恢复把"误触发"从灾难降为"重配一次网" |
| 审计 | — | — | setter 均已有 Serial 日志（"Type-C32输出: 开启"等） | OK；决策 #14 补 REST 请求日志（IP+端点） |

### Section 4: 数据流与交互边界

```
POST /api/switch:  INPUT(type,state) ─▶ VALIDATION(存在? 白名单?) ─▶ QUEUE ─▶ TRANSFORM(setSwitch→GPIO/LVGL/NVS/WS) ─▶ OUTPUT(200+switches)
   nil 路径:       缺参 → 400 JSON（决策 #2）
   空路径:         type="" → 白名单未命中 → 400
   错误路径:       LwIP 断连 → 请求静默死亡（嵌入式可接受，决策 #14 日志留痕）
   竞态路径:       双发同 type → 幂等（后写胜）；写后读回 → 200 响应体即最新状态，无需二次轮询（决策 #2 消除读回竞态）
```

| 交互 | 边界情况 | 处理 |
|---|---|---|
| 30s 轮询 /api/status | 设备正在 OTA | OTA 期间 Web 服务行为不变（既有），轮询方看到连接失败 → 插件降级显示离线（既有探活路径） |
| /api/reset 时设备正充电 | 物理输出随掉电消失 | 契约应注明"重置后输出关闭、需重配网"（已写入修订要求） |
| /api/reboot 后 | WS 客户端中途断帧 | 既有重连行为，插件已处理 |

### Section 5: 代码质量

- **DRY（HIGH）：** 6 键 if/else 链已存在 **3 份**（`toggleSwitch` web_server.cpp:1648、`setSwitch`:1673、`handleWebSocketMessage`:1739）。新端点走 setSwitch 不增第 4 份；共享的 switches JSON 构造抽 `buildSwitchesJson()` 供 `sendSwitchStates`/`/api/status`/`/api/switch` 三处用（决策 #8）。
- **文档失实 2 处（会侵蚀"单一事实源"可信度）：** ① `wifireset()` 位置错（实为 wifi_service.cpp:263）；② "复用 sendSwitchStates 里拼的 JsonObject"不成立——该函数内部构造并直接发送、无返回值。→ 修订要求（决策 #16）。
- **既有 bug（爆炸半径内，决策 #10）：** `lvgl_event.cpp:32` 关屏分支调 `setSwitch("typeC31", false)`（typo）。因 setSwitch 对未知键 no-op，该分支不更新 `USBC1_Switch` 全局量、不触发 WS 广播 → UI 关闭 Type-C1 后，Web/插件看到的仍是"开"。一行修复（`"typeC31"`→`"typeC1"`）。
- **命名/复杂度：** 无新抽象，命名沿用项目风格；各 handler 分支 ≤5。无过度设计。

### Section 6: 测试（摘要；完整测试计划见 Phase 3）

本项目无单测设施（CLAUDE.md：验证=烧录+观察）。测试形态 = **curl 清单 + 串口观察**：
- 正常路径：5 端点各 1 条 curl（含期望状态码/响应体）
- 失败路径：缺参 400、未知 type 400、未知 /api/xxx 404、限流 429
- 敌意 QA：`type=typeC31`（typo 复现）→ 必须 400 且状态不变；1s 内 100 连发 → 无重启、限流生效；reset → 重启后进配网门户且 `GET /` 恢复 200；reboot → curl 收到 302 而非 connection reset
- 混沌：reset 后立即断电 → 重启后 pending 标志仍在（标志先落盘再擦）

### Section 7: 性能

- /api/status 每次调用只读全局缓存（传感器 100ms 定时器刷新），无新增 I2C 事务，30s 轮询可忽略。
- **堆：** 每次请求 ArduinoJson 动态文档 ~1KB；本项目已发生过 49KB 页面堆爆重启（commit c3e8165 的动机），status/info 响应体 <500B，安全；建议 `/api/status` 用 `StaticJsonDocument`（或定容 `JsonDocument`）避免动态分配峰值（实现时注意）。
- 无 N+1、无缓存缺失、无慢路径（最慢 = setSwitch 的 NVS 写 ~ms 级，且在 loop 任务执行）。

### Section 8: 可观测性

- 既有：所有 setter 有 Serial 日志；WS 连接日志（c3e8165 已简化为 client id）。
- 新增（决策 #14）：每条 REST 请求一行 `Serial.printf("[REST] %s %s from %s\n", method, uri, clientIP)`——与项目风格一致，3 行代码。
- 嵌入式无指标设施，串口日志即观测面；runbook 无需（桌面设备）。

### Section 9: 部署与回滚

- 发布：既有 OTA/USB 烧录（platformio.ini `upload_protocol=espota`）；端点随 WiFi 连接自动上线。
- 回滚：回刷旧固件 → 插件自动降级（开关置灰、`--` 占位）→ **插件的优雅降级本身就是 feature flag**，发布风险极低。
- 部分状态：无（单固件镜像）；部署后验证 = Section 6 的 curl 清单（决策 #16）。

### Section 10: 长期轨迹

- **技术债：** 本计划净**偿还**债（抽 builder、修 typo、钉死错误语义）；唯一新增债 = `fw` 字段若继续硬编码（已由决策 #5 的 FIRMWARE_VERSION 消除）。
- **可逆性：5/5**（纯增量路由 + 1 宏 + 1 行修复）。
- **1 年视角：** /api/* 成为规范控制面后，内置 Web 仪表盘与未来 App 都走它——前提是 status 是超集（决策 #3），否则第一次加按口功率就要重切契约。
- **生态一致性：** 设备原生线格式是 JSON（WS），契约选 form-urlencoded——因插件已定而接受，记录为已知不一致（不返工）。

### Section 11: 设计 — **SKIPPED**（无 UI 范围：Phase 0 检出 UI 术语仅 1 处命中，为 `x-www-form-urlencoded` 误报）

### CEO 双声共识表 `[subagent-only]`

```
  维度                                Claude 子代理    Codex    共识
  ──────────────────────────────────── ─────────────── ─────── ─────────────────────
  1. 前提成立?                        大部分成立，P3 部分假  N/A    CONFIRMED（单声）
  2. 是正确的问题?                    最小对、框架错（插件镜像）  N/A  CONFIRMED
  3. 范围校准正确?                    需超集 status + 安全决策   N/A  CONFIRMED
  4. 备选充分探索?                    否（WS/TXT/JSON 未析）     N/A  CONFIRMED（WS 因插件已建出局）
  5. 竞争/市场风险覆盖?               否（commodity 缺口在安全/错误语义） N/A CONFIRMED
  6. 6 个月轨迹健康?                  5 个 regret 场景          N/A  CONFIRMED
```

子代理关键发现（均已对源码逐条核实）：F1 无鉴权 240W（CRITICAL）→ 决策 #15；F2 202 是同步写的误描述 + typo 不可见（HIGH）→ 决策 #2/#10；F3 reset 三连（擦后隐身 + UB erase + 双实现分叉）（HIGH）→ 决策 #5/#6；F4 fw 无来源必说谎（HIGH）→ 决策 #5；F5 302 到不了线路（MEDIUM）→ 决策 #6；F6 LwIP 任务隐患（MEDIUM）→ 决策 #7/#12；F7 发现通道依赖未声明（MEDIUM）→ 决策 #16；F9 `time` 字段是 millis 运行时长非时钟（LOW）→ 修订要求。

### NOT in scope（本契约不做的，含理由）

| 项 | 理由 |
|---|---|
| /api/* 强制 X-Device-Token | 跨仓库耦合：插件是否发 header 无法本仓库验证，强制即破坏"插件零改动"；呈报为品味决策 #15 |
| mDNS TXT 元数据（版本/能力/token 通道） | 插件走 UDP 9999 发现，不读 TXT，无当前消费者 → TODOS.md |
| WS handler 迁入命令队列 | 既有路径今天能跑，本轮改动引入回归风险 → TODOS.md（与决策 #7 配对） |
| 内置 Web 仪表盘迁移到 /api/* | 独立项目，超出契约爆炸半径 → TODOS.md |
| 历史功率数据/曲线端点 | 无存储设施，全新子系统 |
| 插件侧任何改动 | 契约前提：插件零改动 |

### Failure Modes Registry

```
  代码路径            | 失败模式              | 救援? | 测试? | 用户看到        | 日志?
  --------------------|-----------------------|-------|-------|-----------------|-------
  /api/switch 白名单  | typo type             | Y     | Y     | 400 JSON        | Y
  /api/switch 队列    | loop 未消费(断网轮询) | Y     | -     | 请求超时        | Y
  /api/reboot 重启    | 响应未 flush          | Y(#6) | Y     | 302 或连接断    | Y
  /api/reset 擦除     | 擦后不可达            | Y(#5) | Y     | 自动进配网门户  | Y
  /api/reset 擦除     | 句柄未关 UB           | Y(#5) | -     | 正常重启        | -
  /api/* 限流         | 风暴                  | Y(#9) | Y     | 429             | Y
  堆压力(高轮询)      | OOM 重启              | Y     | -     | 设备重启        | Y
```

**CRITICAL GAP：0**（原稿 3 个已关闭，见 Section 2）。

<!-- AUTONOMOUS DECISION LOG -->
## Decision Audit Trail

| # | Phase | Decision | Classification | Principle | Rationale | Rejected |
|---|-------|----------|-----------|-----------|----------|----------|
| 1 | CEO | 模式 = SELECTIVE EXPANSION | 机械 | autoplan 覆盖 | 既有系统功能增强 | EXPANSION/HOLD/REDUCTION |
| 2 | CEO | /api/switch 改 200+switches 响应体；缺参/未知 type → 400+JSON 错误体 | 机械 | P5+P1 | 写是同步的，202 是误描述且让 typo 不可见（typeC31 活例） | 202+读回（原稿） |
| 3 | CEO | /api/status 返回超集（WS 帧同构：mainPower/group1-3/usbA4-5/systemTemp + switches/powerW/temperatureC） | 机械 | P1+P2 | 插件忽略多余字段；避免首次要按口功率时重切契约 | 最小 3 字段 |
| 4 | CEO | 引入 FIRMWARE_VERSION 宏（main.h 单一定义），/api/info 读取，与 Last-verified rev 同规则 bump | 机械 | P1 | src/ 无任何版本来源，硬编码 3.0.0 必永久说谎 | 硬编码 |
| 5 | CEO | /api/reset：先落 factory_reset_pending 标志 → 响应 → delay(300) → restart → 启动见标志则 nvs_flash_erase + wificonfig_flag=true 自动配网 | 机械 | P1 | 纯擦除后设备对 DevDiscovery 隐身（wificonnect 走"无配置跳过"分支），按钮=藏设备 | 裸 nvs_flash_erase（原稿） |
| 6 | CEO | /api/reboot、/api/reset 均"响应先行 + delay(300) 再重启" | 机械 | P5 | ESP.restart() 紧跟 302 时响应来不及上线，插件 raise_for_status 见连接错误 | 立即重启（原稿） |
| 7 | CEO | REST handler 不直调 setSwitch：写命令队列，loop() 消费执行 | 机械 | P1+P5 | handler 跑在 LwIP 任务，直调=LVGL/Preferences 跨任务；既有 WS 路径的隐患不应复制到第 6 处 | 直调（原稿片段） |
| 8 | CEO | 抽 buildSwitchesJson() 共享（sendSwitchStates / /api/status / /api/switch） | 机械 | P4 DRY | 6 键映射已 3 份副本；原稿"复用"说法不成立 | 第 4 份副本 |
| 9 | CEO | /api/* 加 per-IP 简单限流，超限 429 | 机械 | P1+P2 | 文档安全注记自己要求；在爆炸半径内 | 无限流（原稿） |
| 10 | CEO | 修 lvgl_event.cpp:32 `typeC31`→`typeC1` | 机械 | P2 | setSwitch 对 typo no-op：关屏分支不更新全局量不广播，Web/插件状态漂移 | 不修（超范围） |
| 11 | CEO | mDNS TXT 元数据 → 推迟 TODOS.md | 机械 | P3 | 插件走 UDP 9999，无 TXT 消费者 | 现在实现 |
| 12 | CEO | WS handler 迁命令队列 → 推迟 TODOS.md | 机械 | P3 | 既有路径可用，混入本轮有回归风险 | 与 #7 一起做 |
| 13 | CEO | state 解析：`=="1"`→true，其余→false | 机械 | P5 | 垃圾输入方向为"关"，240W 负载安全方向 | 严格 "1"/"0" 否则 400 |
| 14 | CEO | 每条 REST 请求 Serial 日志（method+uri+clientIP） | 机械 | P2 | 与项目既有日志风格一致，3 行 | 不记 |
| 15 | CEO | 写端点鉴权策略（无鉴权 vs token 可选 vs token 强制）→ **品味决策，呈报最终闸门** | 品味 | — | 文档安全注记自己留白；token 强制要求插件改动（跨仓库不可验证）；设备既有面已全裸 | — |
| 16 | CEO | 文档修订：补 curl 验证清单；更正 wifireset 位置；声明 UDP/mDNS 依赖；注明 time=运行时长；注明 reset 后输出关闭 | 机械 | P1 | "单一事实源"文档零验证命令+2 处失实 | 不修文档 |

## Phase 3: Eng Review（架构与测试）

**Codex：不可用 → 子代理单声 `[subagent-only]`**

### Step 0 范围挑战

- 复杂度检查：1 个源文件 + 1 宏 + 1 行修复，无新模块（命令队列是 ~30 行静态代码，非新服务）。通过。
- 既有代码映射：见 CEO 0B 表（全部核实为真）。
- 搜索检查：**ESPAsyncWebServer 自带限流？无内置**（需 ~20 行自写 per-IP 计数）；**ArduinoJson 7 定容序列化？** 有（`serializeJson(doc, buf, size)`）[Layer 1]。无自造轮子。
- TODOS 交叉引用：TODOS.md 不存在（本审查创建）。
- 完整性检查：原稿是"快捷方式"契约（202 读回、建议式安全、零验证）→ 按 Boil the Ocean 补全（决策 #2/#5/#6/#9/#16 等）。

### Eng 双声共识表 `[subagent-only]`

```
  维度                              Claude 子代理    Codex    共识
  ───────────────────────────────── ─────────────── ─────── ─────────────────────
  1. 架构健全?                      否：A1 跨任务竞态(240W 路径)  N/A   CONFIRMED（单声，已核实 web_server.cpp:1486-1586 LVGL 调用点 + flash.cpp:3 共享句柄）
  2. 测试覆盖充分?                  否：T1 零验证程序          N/A   CONFIRMED
  3. 性能风险已处理?                否：E3 无限流无堆预算(有 OOM 前科 c3e8165) N/A CONFIRMED
  4. 安全威胁已覆盖?                否：S1 无鉴权+CSRF 未提     N/A   CONFIRMED
  5. 错误路径已处理?                否：E1 畸形输入全 202 假成功 N/A   CONFIRMED
  6. 部署风险可控?                  是：纯增量+插件降级=feature flag N/A  CONFIRMED
```

子代理 15 项发现（C1/A1/E1/S1/C2/T1 为 HIGH+），与 CEO 阶段交叉验证：**A1=决策 #7、E1/E2=决策 #2、C1=决策 #5、C2=决策 #6、A2=决策 #8、E3=决策 #9、C3=决策 #4、C6=决策 #10、C5=决策 #16** 全部收敛一致，无跨模型张力（单声模式）。新增 Eng 独有发现 7 项 → 决策 #17-#25。

### Section 1: 架构（Eng 视角）

**ASCII 依赖图（实现后）：**

```
 loop 任务（Arduino，LVGL 泵 + flash 句柄的所有者）
   │
   │  main.cpp:loop()
   ├── display_task() → lv_task_handler()
   ├── web_server_run()（WS 100ms 广播）
   └── drain_switch_queue() ★新：消费 FreeRTOS 队列
         └── setSwitch(type,state) → setTypeXOutput() → GPIO + LVGL + NVS + WS 广播

 LwIP/tcpip 任务（ESPAsyncWebServer 回调上下文）
   │
   ├── GET /api/status   → buildSwitchesJson() + 传感器全局缓存 → 静态缓冲序列化 → 200
   ├── GET /api/info     → FIRMWARE_VERSION + WiFi.macAddress() → 200
   ├── POST /api/switch  → 参数校验(400) → 限流(429) → 入队 → 200+switches（★新：不直调 setSwitch）
   ├── POST /api/reboot  → 200+JSON → delay(300) → ESP.restart()
   └── POST /api/reset   → 写 factory_reset_pending(独立命名空间) → 200 → delay(300) → restart
                              启动时(loop 任务,网络前)：见标志 → nvs_flash_erase → 清标志 → wificonfig_flag=true

 既有并行通道：WS /ws、UDP 9999(仅 WiFi 连接)、mDNS、OTA 3232 —— 均不改
```

**发现（含置信度）：**
- **[P1] (conf 9/10) A1 跨任务竞态**（=决策 #7）：handler 跑在 tcpip 任务；`setTypeXOutput` 全族触碰 LVGL（web_server.cpp:1486,1492,1505,1511,1524,1530,1542,1548,1561,1567,1580,1586 共 12 处 `lv_obj_*`）+ 共享 `Preferences flash`（flash.cpp:3）。WS 路径已有此隐患（web_server.cpp:1739-1756），REST 连发开关会放大它。→ 命令队列。
- **[P2] (conf 8/10) A3 门户窗口未声明**（→决策 #17）：配网门户期间 `web_server_stop()`（wifi_service.cpp:82）让出 80 端口 → `/api/*` 离线。reset 后必经此窗口，契约必须写明。
- **[P2] (conf 7/10) C2 补充**（细化决策 #6）：Python 风格客户端会**跟随 302** 去拉 49KB `GET /`，恰在设备垂死时 → 改为 200+小 JSON（决策 #21）。
- 部署风险：纯增量 + 插件降级兜底 → 无阻塞。

### Section 2: 代码质量（Eng 视角）

- **[P2] (conf 8/10) A2 DRY**（=决策 #8）：6 键映射 3 份 if/else + 1 份 JSON 构造（sendSwitchStates 内部）；"复用"说法失实 → 抽 `buildSwitchesJson(JsonObject&)` 三处共用。
- **[P3] (conf 8/10) C5 文档失实**（=决策 #16）：wifireset 位置、send() 重载描述（现状节写 String 重载，实际是 c3e8165 引入的 PROGMEM 重载——新响应不得踩 String 重载的 49KB 堆拷贝陷阱）。
- **[P2] (conf 9/10) C6 typo**（=决策 #10）：lvgl_event.cpp:32 `typeC31`。
- 命名/复杂度：新代码 handler 均 ≤5 分支，队列 drain 单函数；无过度设计。

### Section 3: 测试评审（不可跳过）

**测试框架检测：** 无（CLAUDE.md："验证 = 烧录 + 观察"；test/ 仅 README）。→ 按嵌入式惯例产出 curl + 串口 + 物理观测的验收程序，已写测试计划工件：
`~/.gstack/projects/yujianhui21-ChargingStation3.0/yjh-main-eng-review-test-plan-20260817-144537.md`

**覆盖图（代码路径 × 用户流）：**

```
CODE PATHS                                        USER FLOWS
[+] web_server.cpp                                 [+] 开关写读闭环（6 路×2 态）
  ├── /api/status handler                           ├── [GAP→计划#1] 正常 200+交叉核对 WS 仪表盘
  │   ├── [GAP→计划#1] 正常路径                      ├── [GAP→计划#2] 物理观测(GPIO15/16/47/48/42)+屏同步
  │   ├── [GAP→计划#1] 启动早期(0/25.0 种子)         └── [GAP→计划#2] 断电重启持久化
  │   └── [GAP→计划#6] 紧循环 1000 次(堆/限流)      [+] 错误路径
  ├── /api/info handler                             ├── [GAP→计划#3] 缺参 400×2
  │   └── [GAP→计划#1] fw 字段=FIRMWARE_VERSION     ├── [GAP→计划#3] typeC31 typo → 400 且状态不变
  ├── /api/switch handler                           ├── [GAP→计划#3] 未知路由 404
  │   ├── [GAP→计划#3] 缺参/未知 type → 400         └── [GAP→计划#3] 垃圾 state → 安全方向(关)
  │   ├── [GAP→计划#6] 限流 429                     [+] 生命周期
  │   ├── [GAP→计划#6] 100 连发(队列/堆/NVS)        ├── [GAP→计划#4] reboot 200 完整到达→重启→恢复
  │   └── [GAP→计划#6] 并发 WS+REST(跨任务回归)      ├── [GAP→计划#5] reset 200 到达→自动配网→恢复
  ├── /api/reboot handler                           └── [GAP→计划#6] reset 后立即断电(pending 存活)
  │   └── [GAP→计划#4] 响应先于 restart             [+] 回归(既有功能)
  └── /api/reset handler                            └── [GAP→计划#2] REST 改开关后 WS 广播仍正确
      ├── [GAP→计划#5] 正常 reset+恢复路径
      └── [GAP→计划#6] 断电混沌(pending 标志)

COVERAGE: 0/15 路径有既有测试（本项目无测试设施）→ 全部 GAP 由测试计划工件的 curl/串口/物理观测程序承接
```

**2 点周五会坏什么**（子代理原话，已核实）：无鉴权客户端/故障插件打爆 `/api/switch`（A1/E3）；reboot 响应丢失导致插件重试风暴（C2）；reset 后设备隐身导致"远程修"不可能（C1）。三条全部被决策 #2/#5/#6/#7/#9 + 测试计划 #4/#5/#6 覆盖。

### Section 4: 性能

- **[P2] (conf 7/10) E3 限流+堆预算**（细化决策 #9 → #23）：per-IP 写 ≤5/s、读 ≤10/s，超限 429（~20 行自写计数）；`/api/status` 用静态 `char[256]` 缓冲序列化（决策 #18），消灭每请求 3 次堆分配——设备有 OOM 重启前科（c3e8165）。
- **[P3] (conf 8/10) E4 启动早期假读数**（→决策 #19）：`powerW:0`、`temperatureC:25.0`（adc.cpp:22-26 种子）→ 契约声明"缓存值、启动早期为零/种子"，插件显示 `--`。
- 慢路径：setSwitch 的 NVS 写 ms 级，在 loop 任务执行（决策 #7 顺带把 NVS 页擦除 CPU 卡顿从 tcpip 任务移回 loop 任务）。
- 无 N+1、无缓存缺失（传感器 100/200ms 定时器已缓存）。

### Eng 审计轨迹（续）

| # | Phase | Decision | Classification | Principle | Rationale | Rejected |
|---|-------|----------|-----------|-----------|----------|----------|
| 17 | Eng | 契约声明：配网门户期间（含 reset 后恢复窗口）`/api/*` 离线（port 80 被 WiFiManager 占用，wifi_service.cpp:82） | 机械 | P1 | 插件读"离线"是预期行为，不写=插件当成故障 | 不声明 |
| 18 | Eng | /api/status 序列化到静态 char[256] 缓冲 + 定容 JsonDocument | 机械 | P5+P1 | 每请求 3 次堆分配 × 风暴轮询 = OOM 前科设备上的定时炸弹（c3e8165） | 堆 String（原稿风格） |
| 19 | Eng | 契约声明 /api/status 值为 100/200ms 缓存，启动早期 powerW=0/temperatureC=25.0 种子，插件应显示 -- | 机械 | P1 | 25.0° 是 plausible 假读数（adc.cpp:22-26），不声明=插件显示假温度 | 不声明 |
| 20 | Eng | 契约明示 CSRF 攻击面（form POST 是 CORS simple request，局域网任意网页可触发写端点）；缓解与决策 #15 联动，若选无鉴权则写日志+顶部风险声明 | 机械 | P1 | 子代理新发现；REST 比既有 WS 通道更容易被 CSRF 滥用 | 不提（原稿） |
| 21 | Eng | /api/reboot 弃 302 改 200+小 JSON 响应体 | 机械 | P5 | 客户端跟随 302 会在设备垂死时拉 49KB 首页 → ConnectionError；"302 即可"是双重错误保证 | 302（原稿） |
| 22 | Eng | /api/reset 的 nvs_flash_erase 移到启动路径（loop 任务、网络启动前） | 机械 | P1 | tcpip 任务擦活 WiFi 栈的 NVS 是 UB + 10ms CPU 卡顿；与决策 #5 的 pending 标志合流后一处消除三问题 | 请求内擦除（原稿） |
| 23 | Eng | 限流数值钉死：写 ≤5/s、读 ≤10/s（per 源 IP），超限 429 | 机械 | P1 | 原稿"N 次"无 N=不可执行契约；5/10 对 30s 轮询插件绰绰有余 | 无限流/无限流值 |
| 24 | Eng | 契约枚举 NVS 命名空间与 reset 后果（"setting" 含 WiFi 凭据 flash.cpp:103-117、"storage"、WiFiManager、"ota"） | 机械 | P1 | eraseConfig()+nvs_flash_erase() 并列=双实现歧义；命名空间布局是 reset 语义的地基 | 双函数并列（原稿） |
| 25 | Eng | 契约"现状"节更正 send() 重载描述并警示 String 重载堆拷贝陷阱 | 机械 | P1 | 现状节与实际代码（c3e8165 后）不符，实现者照抄会重蹈 49KB 堆拷贝 | 保留原文 |

### Eng 完成摘要

```
Step 0 范围挑战:   通过（1 文件+1 宏+1 行，无新服务）
Section 1 架构:    4 项发现（1 HIGH=决策 #7 细化, 3 新=决策 #17/#21/#22）
Section 2 质量:    3 项发现（=决策 #8/#16/#10 收敛）
Section 3 测试:    覆盖图 15 路径, 0 既有测试, 测试计划工件已写盘
Section 4 性能:    2 项发现（=决策 #18/#23/#19）
NOT in scope:      见 CEO 节（token/mDNS TXT/WS 迁移/仪表盘迁移/历史数据/插件改动）
What already exists: 见 CEO 0B
CRITICAL GAP:      0（原稿隐含 6 个全部关闭：#2/#5/#6/#7/#9/#16）
Outside voice:     子代理单声（codex 未安装）
并行化:            顺序实现（全部触及 web_server.cpp 同一模块），无并行机会
Lake Score:        6/6 新决策均选完整选项
```

## Phase 3.5: DX Review（开发者体验）

**模式：DX POLISH（自动判定）| 产品类型：API/Service（局域网设备 API）| Codex 不可用 → `[subagent-only]`**

### 开发者画像卡（0A，自动推断）

```
TARGET DEVELOPER PERSONA
========================
Who:       自动化/创客型开发者（本人或社区用户），会写 Python/shell 脚本
Context:   设备已在其局域网内；经 UDP 9999 或 mDNS 发现后想读功率/温度、切开关
Tolerance: ~10 分钟；验收标准 = "第一条 curl 一次成功"
Expects:   发现即有下一步指引；curl 示例可直接复制；错误可读；版本号可信
```

### 竞争基准（0C，参考基准——本环境无 WebSearch）

| 工具 | TTHW（发现→首条 API 调用） | 值得学的 DX 选择 |
|---|---|---|
| ESPHome | ~2 min | 设备自描述（description/OpenAPI） |
| Shelly | ~2 min | 发现即带完整设备元数据；写端点带 token |
| Tasmota | ~3 min | `status 0` 全量自描述端点 |
| **本项目（现状）** | **∞（仓库外开发者）/ 20-40 min（仓库内中文读者）** | 发现响应无任何"下一步"；API 文档只存在于 git 仓库 |

**目标档：Competitive（≤5 min）**——发现→首条 curl 一次成功。

### 魔法时刻（0D，自动判定：P5 最低成本载体）

"第一条 `curl http://<ip>/api/status` 返回真实功率/温度 JSON"。载体 = **Quick Start 复制粘贴 curl**（文档顶部 + 发现响应内 `docs` 字段指向），不做 playground/视频。

### 共情叙事（0B）

> 我在局域网里跑了 UDP 广播，收到一个 JSON：`{"type":"ChargingStation","name":"多协议桌面充电站3.0","ip":"192.168.1.100","mac":"..."}`。很好——但然后呢？里面没有端口、没有文档、没有任何下一步。我打开 `http://192.168.1.100/`，是一个中文仪表盘页面，一个字的 API 提示都没有。我翻了仓库（假如我知道仓库存在），找到一份 200 多行中文"插件对接契约"，里面全是固件侧 C++ 片段，没有一条 curl。我按直觉发了一条 JSON——整个设备的其他通道都是 JSON 啊——`{"type":"fan","state":true}`，回了 `202 Accepted`。风扇没转。我读回状态，没变。我不知道是格式错了、键名错了、还是设备坏了。第 15 分钟，我关了终端。

### 开发者旅程图（0F）

| 阶段 | 开发者动作 | 摩擦点（审查前） | 审查后状态 |
|---|---|---|---|
| 1. 发现 | UDP 广播 / mDNS | 响应无 api/docs/fw 字段（G-1）；README 示例缺 type 字段（G-2） | fixed（决策 #26/#35） |
| 2. 评估 | 读文档 | 文档只有仓库内、中文、实现视角（D-2/D-4）；无 OpenAPI | fixed/partial（#34/#36 品味决策） |
| 3. 连接 | 无（HTTP 免配置） | — | ok |
| 4. Hello World | 首条 curl | JSON 写→202 假成功（E-1）；无 Quick Start（D-1） | fixed（#28/#34） |
| 5. 实际使用 | 轮询+切开关 | 字段命名三套（E-3）；种子假读数（E-4）；门户期离线未声明 | fixed（#30/#31/Eng #17） |
| 6. 调试 | 处理错误 | 零错误契约，0/5 Stripe（C-1）；404 是框架文本（G-1） | fixed（#27/#29） |
| 7. 升级 | 固件更新后核对 | fw 必说谎（U-1）；无兼容策略/变更日志（U-3） | fixed（#33/CEO #4） |
| 8. 破坏性操作 | 重启/恢复出厂 | reboot 响应丢失（Eng #6）；reset=设备消失（U-4） | fixed（Eng #6/CEO #5） |
| 9. 安全加固 | 担心访客网络 | token 只是"建议"，无开启途径（U-5） | 呈报品味决策 #15（含 U-5 的 opt-in 选项） |

### 首次开发者困惑报告（0G，节选）

```
T+0:00  UDP 广播 → JSON 回来，没有下一步指引        → 决策 #26 解决
T+2:00  打开 http://ip/ → 中文仪表盘，无 API 提示    → 决策 #27（GET /api 路由索引）解决
T+8:00  翻仓库找到 api.md → 全是 C++，没有 curl     → 决策 #34（Quick Start 前置）解决
T+13:00 发 JSON 写请求 → 202 假成功，风扇没转        → 决策 #28（接受 JSON）+ #29（错误信封）解决
T+18:00 换 form 格式 → 成功。但 typo 一次 → 又是 202 → 决策 #2（400+信封）解决
T+25:00 想核对固件版本 → /api/info 没有，或永远是 3.0.0 → CEO #4 + #33 解决
```

### 8 维评分（审查前 → 审查后）

| 维度 | 前 | 后 | 依据 |
|---|---|---|---|
| 1 上手体验 | 2 | 8 | 前：仓库外 TTHW=∞（G-1/G-2 已核实：唯一路由是 GET /，无 onNotFound）；后：发现响应带 api/docs/fw + Quick Start curl |
| 2 API 设计 | 5 | 8 | 端点/字段名本身可猜测（子代理确认）；扣分项全在格式分裂（E-1/E-2）与命名三套（E-3）→ #28/#30 修复 |
| 3 错误信息 | 0 | 8 | 前：7 条错误路径全部 0/5 Stripe（C-1 逐条追踪）；后：统一信封 + 每端点失败矩阵（#29） |
| 4 文档 | 2 | 7（含 #36 则 8） | 前：零客户端示例、实现简报式 IA（D-1/D-2）、3 处失实（D-3 已核实）；后：消费规范前置 + README 补节（#34/#35） |
| 5 升级路径 | 2 | 8 | 前：fw 无来源（U-1 已核实）、无兼容策略（U-3）；后：FIRMWARE_VERSION + contract 版本 + 兼容政策 + 变更日志（#33/CEO #4） |
| 6 开发环境 | 4 | 6 | curl 即可用（好）；无 mock/SDK/CI（对单消费者局域网设备可接受）；测试计划工件补了验证面 |
| 7 社区生态 | 3 | 3 | 开源硬件（oshwhub）+ 个人项目；本契约不改变此项（NOT in scope） |
| 8 DX 度量 | 0 | 4 | 前：无任何度量；后：Last-verified rev 规则修正（#33）+ contract 版本可断言；桌面设备无需埋点 |
| **总体** | **~2.5** | **~7**（含 #36 则 ~7.5） | TTHW：∞ → 目标 ≤5 min |

### DX Scorecard

```
+====================================================================+
|              DX PLAN REVIEW — SCORECARD                             |
+====================================================================+
| TTHW                 | ∞/20-40 min → ≤5 min (Competitive tier)     |
| Competitive Rank     | Red Flag → Competitive                      |
| Magical Moment       | designed — via Quick Start 复制粘贴 curl     |
| Product Type         | API/Service（局域网设备 API）                 |
| Mode                 | DX POLISH                                   |
| Overall DX           | 2.5/10 → 7/10                               |
+--------------------------------------------------------------------+
| DX PRINCIPLE COVERAGE                                               |
| Zero Friction      | gap → covered（#26/#34：发现即指引+首条 curl）   |
| Learn by Doing     | gap → covered（Quick Start + 路由索引 /api）     |
| Fight Uncertainty  | gap → covered（#29 统一错误信封+失败矩阵）       |
| Opinionated+Escape | gap → 呈报（#15 品味决策：token opt-in）        |
| Code in Context    | gap → covered（示例带真实字段/真实输出）         |
| Magical Moments    | designed（首条 status curl 返回真实读数）        |
+====================================================================+
```

### DX 审计轨迹（续）

| # | Phase | Decision | Classification | Principle | Rationale | Rejected |
|---|-------|----------|-----------|-----------|----------|----------|
| 26 | DX | UDP 发现响应追加 `"api":"http://<ip>/api"`、`"docs":"http://<ip>/api/docs"`、`"fw":"<FIRMWARE_VERSION>"` 字段（附加，插件忽略） | 机械 | P1（零摩擦 T0） | 发现响应是开发者唯一在网内的信息源；无下一步指引=TTHW 无穷 | 保持现有 4 字段 |
| 27 | DX | 新增 `GET /api` → 200 JSON 路由索引（5 端点+方法+一句话）；注册 `onNotFound`：未知 /api/* → JSON 404+路由索引（替换框架 "File Not Found" 文本） | 机械 | P1 | 404 是开发者最常碰的第一个"错误"，0/5 Stripe 的框架文本=第一分钟流失 | 框架默认 404 |
| 28 | DX | /api/switch 同时接受 JSON body（`{"type":"fan","state":true}`，按 Content-Type 分支）与 form-urlencoded | 机械 | P1+P5 | 设备其余全通道都是 JSON；发 JSON 回 202 假成功=240W 端点最坏失败类（E-1）；统一线格式消灭格式分裂（E-2） | 仅 form+415 |
| 29 | DX | 统一错误信封 `{"error":{"code","message","param","doc"}}`：code 英文 snake_case（invalid_type/missing_param/rate_limited…），message 英文短句；每端点钉死失败矩阵（条件→状态码→code） | 机械 | P1 | 7 条错误路径 0/5 Stripe（C-1 逐条核实）；插件只要求成功路径 2xx，信封不影响插件 | 单键 `{"error":"str"}`（CEO #2 原形） |
| 30 | DX | /api/info 增加 `ports` 对象：6 路输出的中英文可读名，显式标注 usbA 开关 ↔ usbA4/usbA5 传感器 ↔ GPIO 的对应 | 机械 | P1 | 同一物理口三套命名（usbA/usbA4/usbA5，E-3 已核实 web_server.cpp:1871-1876）；typeC32/typeC1 无人类可读名 | 只文档说明 |
| 31 | DX | /api/status 增加 `ready` 布尔（传感器首次采样后为 true） | 机械 | P1 | 启动早期 powerW=0/temperatureC=25.0 是 plausible 假读数（E-4/Eng #19 已核实 adc.cpp:22-26）；ready 是附加字段，插件忽略 | 仅文档声明 |
| 32 | DX | /api/info 字段钉死 required/optional（name/model/deviceType/fw/mac 必填；ports/powerW/temperatureC 可选） | 机械 | P1 | "字段可按需增减"=消费者无法合法写客户端（E-6） | 保留原文 |
| 33 | DX | 契约兼容政策：只增不改；改名保留旧键一个版本（deprecation echo）；`/api/info` 与发现响应携带 `contract:"1.0"` 版本；变更日志节（每 rev 一行：日期/哈希/变更）；Last-verified rev bump 规则改为"**线契约变更时** bump"（原规则"固件每次改动都 bump"会使其永远失效） | 机械 | P1 | 无版本策略时插件的字段钉死是唯一的"兼容保证"（U-3）；rev 规则自相矛盾（U-2） | 无政策/原规则 |
| 34 | DX | 文档重排：消费规范前置（Quick Start 5 条 curl+精确期望输出 → 端点 → 错误矩阵 → 安全注记），实现指针降为附录"固件实现者" | 机械 | P5 | 文档是实现简报式 IA（D-2）：插件状态 12 行+固件内部细节挡在契约前；消费规范才是这份文档的第一读者 | 维持现结构 |
| 35 | DX | README 网络服务节新增 REST API 小节（5 条 curl+期望输出+指向 docs/api.md）；更正发现回复示例补 `"type"` 字段（README.md:254 现状缺 type，与 discovery.cpp:49 不一致——已核实） | 机械 | P2（爆炸半径内） | README 是发现者真正会读的文档（G-2 已核实 README.md:190-255 从未提 /api/*）；示例与代码已漂移 | 只改 api.md |
| 36 | DX | OpenAPI：新增 `GET /api/openapi.json`（5 端点机器可读规范，PROGMEM 静态 ~2-3KB）+ 发现响应 docs 字段指向它；Quick Start 双语（中+英） | **品味** | — | 唯一现有消费者是已建好的插件；OpenAPI 主要服务未来消费者（其他 App/Home Assistant）；但 #26 的 docs 字段需要真实落点，openapi.json 是最自然的机器可读目标 | 仅中文文档+英文错误码（最小） |
| 37 | DX | token opt-in 方案并入品味决策 #15：默认关（插件零影响）；可在 Web HTML 页展示/重置 token（index_html 加一小节，无需 SquareLine）；一旦设置，写端点强制 `X-Device-Token`；文档写明"开启后 DevDiscovery 插件写操作失效" | 品味 | — | U-5：安全注记的缓解措施无开启途径="文档建议你可能会"不是 escape hatch；CSRF 缓解（Eng #20）需要具体载体 | 见 #15 选项 |

### 最终闸门裁定（2026-08-18）

| # | Phase | Decision | Classification | 裁定 | 后果 |
|---|-------|----------|-----------|------|------|
| 38 | Gate | D2 鉴权策略（#15/#37） | 用户裁定 | **A 无鉴权 + 风险声明**（用户覆盖推荐项 B） | 契约顶部"风险声明"节落地（CSRF 明示 + 写日志 + 限流）；token 不实现，转 P3 TODO |
| 39 | Gate | D3 OpenAPI（#36） | 用户裁定 | **B 仅中文文档**（用户覆盖推荐项 A） | 不新增 openapi.json；#26 的发现响应 `docs` 字段指向 GitHub 仓库 docs/api.md URL（指针不悬空） |
| 40 | Gate | D4 总闸门 | 用户裁定 | **A 批准，应用修订** | 契约正文重写为 v1.0 修订版（消费规范前置）；TODOS.md 建档 3 项推迟项 |

### CEO 完成摘要（补记）

```
+====================================================================+
|            MEGA PLAN REVIEW — COMPLETION SUMMARY (CEO)             |
+====================================================================+
| Mode selected        | SELECTIVE EXPANSION                         |
| System Audit         | 源码无 TODO；git 史显示 OTA 断点续传已重构     |
| Step 0               | 方案 B（5 端点全落地+审查修正），前提闸门已过   |
| Section 1  (Arch)    | 3 issues（#7/#17/#21/#22 相关）              |
| Section 2  (Errors)  | 9 路径映射，0 CRITICAL GAP（3 个已关闭）      |
| Section 3  (Security)| 5 威胁，1 HIGH 未缓解（#15 呈报）            |
| Section 4  (Data/UX) | 8 边界，0 未处理（200+状态后读回竞态消除）     |
| Section 5  (Quality) | 4 issues（DRY/失实×2/typo）                 |
| Section 6  (Tests)   | 摘要产出，完整计划见 Phase 3                  |
| Section 7  (Perf)    | 2 issues（堆/限流）                          |
| Section 8  (Observ)  | 1 gap（REST 请求日志 → #14）                 |
| Section 9  (Deploy)  | 0 风险（纯增量+插件降级=feature flag）        |
| Section 10 (Future)  | Reversibility: 5/5，净偿还债                 |
| Section 11 (Design)  | SKIPPED（无 UI 范围）                        |
+--------------------------------------------------------------------+
| NOT in scope         | 6 项                                        |
| What already exists  | 8 项映射                                    |
| Dream state delta    | 已写                                        |
| Error/rescue registry| 9 方法，0 CRITICAL GAP                       |
| Failure modes        | 7 行，0 CRITICAL GAP                         |
| Outside voice        | 子代理单声（codex 未安装）                    |
| Lake Score           | 15/16 自动决策选完整选项（1 项=呈报品味）       |
+====================================================================+
```

### DX 双声共识表 `[subagent-only]`

```
  维度                              Claude 子代理    Codex    共识
  ───────────────────────────────── ─────────────── ─────── ─────────────────────
  1. 上手 < 5 min?                  否：仓库外 TTHW=∞（G-1 已核实）  N/A  CONFIRMED（单声）
  2. API 命名可猜测?                是（端点/字段名），格式分裂否      N/A  CONFIRMED
  3. 错误信息可行动?                 否：0/5 Stripe×7 路径（C-1）     N/A  CONFIRMED
  4. 文档可找到且完整?               否：仅中文仓库内+零客户端示例      N/A  CONFIRMED
  5. 升级路径安全?                   否：fw 无来源+无兼容政策（U-1/U-3）N/A  CONFIRMED
  6. 开发环境无摩擦?                 部分：curl 即可用，无 mock/SDK    N/A  CONFIRMED
```

### DX Implementation Checklist

```
DX IMPLEMENTATION CHECKLIST
============================
[x] 发现→首条 curl ≤ 5 min（#26 api/docs 字段 + #34 Quick Start）
[x] "安装"零步骤（HTTP 免配置，局域网即插）
[x] 首条命令产生有意义输出（/api/status 真实功率/温度，#31 ready 防假读数）
[x] 魔法时刻 via Quick Start 复制粘贴 curl（0D 载体）
[x] 每个错误含 problem+cause+fix（#29 统一信封 code/message/param/doc）
[x] API 命名可猜测（端点名 conventional；#30 ports 补人类可读名）
[x] 每参数有合理默认（GET 端点无参数；POST 参数缺失→明确 400）
[x] 文档含可直接复制的示例（#34/#35：5 条 curl+精确期望输出）
[x] 示例展示真实用例（切风扇/读功率，非 hello world）
[x] 升级路径有迁移文档（#33 兼容政策+变更日志；contract 版本可断言）
[x] 破坏性变更有弃用窗口（#33 deprecation echo：旧键保留一个版本）
[~] 类型支持 N/A（裸 HTTP 设备 API，无 SDK 语言问题）
[~] CI/CD 免配置 N/A（设备侧，非库）
[x] 免费无门槛（局域网设备，无账户/计费）
[x] 变更日志存在（#33 新增节，随 contract 版本维护）
[~] 文档搜索 N/A（单文件契约，<300 行）
[~] 社区通道 N/A（开源硬件 oshwhub + GitHub issues，既有）
```

### 跨阶段主题（3 阶段独立命中 = 高置信信号）

- **主题 A：写端点错误语义** — CEO(F2) + Eng(E1/E2) + DX(E-1/C-1/C-2) 三阶段独立命中"202 假成功"。收敛解：决策 #2/#28/#29。
- **主题 B：/api/reset = 设备消失** — CEO(F3) + Eng(C1) + DX(U-4) 三阶段独立命中。收敛解：决策 #5/#22 + 契约声明完整生命周期。
- **主题 C：版本号无来源** — CEO(F4) + Eng(C3) + DX(U-1/U-2) 三阶段独立命中。收敛解：CEO #4（FIRMWARE_VERSION）+ DX #33（contract 版本+rev 规则修正）。
- **主题 D：无鉴权 + CSRF** — CEO(F1) + Eng(S1) + DX(C-3/U-5) 三阶段独立命中。唯一未收敛项 → 品味决策 #15（含 DX #37 的 opt-in 选项）。

## GSTACK REVIEW REPORT

| Review | Trigger | Why | Runs | Status | Findings |
|--------|---------|-----|------|--------|----------|
| CEO Review | `/plan-ceo-review` | Scope & strategy | 1 (via /autoplan) | clean | SELECTIVE_EXPANSION；10 findings（F1-F10）；0 critical gaps；consensus 6/6（subagent-only） |
| Eng Review | `/plan-eng-review` | Architecture & tests (required) | 1 (via /autoplan) | clean | 15 findings；0 critical gaps；consensus 6/6；测试计划工件已写盘 |
| Design Review | `/plan-design-review` | UI/UX gaps | 0 | skipped | 无 UI 范围（Phase 0 检出 1 处误报） |
| DX Review | `/plan-devex-review` | Developer experience gaps | 1 (via /autoplan) | clean | 21 findings（3 critical）；2.5→7/10；TTHW ∞→≤5min |
| Outside Voice | autoplan dual voices | Cross-model consensus | 3 (subagent-only) | clean | codex CLI 未安装；单声模式无跨模型张力 |

- **VERDICT:** CEO + ENG + DX CLEARED — 最终闸门已批准（2026-08-18）：鉴权=无鉴权+风险声明（用户裁定）、OpenAPI=仅中文文档（用户裁定）；40 项决策、26 项实现任务；契约正文已重写为 v1.0 修订版，可进入实施。

NO UNRESOLVED DECISIONS
