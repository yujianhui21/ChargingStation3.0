# ChargingStation3.0 — 多协议桌面充电站 V3.0

桌面充电站 3.0 固件源码及 UI 文件仓库。基于 ESP32-S3，配 240x240 TFT 显示屏，支持 LVGL 图形界面、多协议充电输出控制、功率监测、WiFi 网页控制与天气显示。

**项目发布地址：** https://oshwhub.com/ikalyes/duo-xie-yi-zhuo-mian-chong-dian-zhan-3-0

Copyright ©️ iKalys 2025
License — CERN-OHL-P v2

---

## 硬件规格

| 项目 | 参数 |
|---|---|
| MCU | ESP32-S3（模组：ESP32-S3-WROOM-1U-N16R8，16MB Flash + 8MB PSRAM） |
| 框架 | Arduino (PlatformIO) |
| 显示屏 | 240×240 TFT (TFT_eSPI 驱动) |
| GUI | LVGL 8.3.11 + SquareLine Studio 1.5.1 |
| 分区表 | partitions/ota_8MB.csv (双 OTA 分区：app0@0x10000 / app1@0x400000，各 ~4MB，支持断点续传 OTA) |
| Flash | 16MB（模组）；固件按 8MB 分区表构建。8MB octal PSRAM 当前构建**未启用**（如需启用：`platformio.ini` 增加 `board_build.arduino.memory_type = "esp32s3_default_octal"`） |

## GPIO 引脚定义

| GPIO | 功能 |
|---|---|
| 1 | ADC0 — USB-A1 电压检测 |
| 2 | ADC1 — USB-A2 电压检测 |
| 3 | ADC2 — NTC 温度检测 |
| 4 | INA3221 SCL (I2C0 / `Wire`) |
| 5 | INA3221 SDA (I2C0 / `Wire`) |
| 6 | INA219 SDA (I2C1 / `Wire1`) |
| 7 | INA219 SCL (I2C1 / `Wire1`) |
| 15 | USB-C 3.2 开关控制 |
| 16 | USB-C 1 开关控制 |
| 39 | 按键 LEFT |
| 40 | 按键 ENTER |
| 41 | 按键 RIGHT |
| 42 | NeoPixel RGB LED 数据 |
| 47 | 风扇控制 (LEDC ch1 PWM) |
| 48 | USB-A 开关控制 |

---

## 构建与开发

### 环境要求

- [PlatformIO](https://platformio.org/) (VS Code 插件 或 CLI)
- Python 3.x

### 编译 & 烧录

> 无线 OTA 使用断点续传脚本，见下方「OTA 无线固件升级（断点续传）」。
> 以下命令在 Windows PowerShell 中**可直接复制运行**（在项目根目录下执行）。
> esptool 省略 `--port` 时**自动检测串口**；机器上有多个串口设备时自动检测可能选错，
> 此时在命令里加 `--port COMx`（端口号见 Windows 设备管理器 → 端口(COM 和 LPT)）。

```powershell
# 编译固件
pio run

# 烧录（推荐）：PlatformIO 自动检测串口，无需任何参数
# 注意：只写 app0 分区 (0x10000)，双 OTA 分区注意见下方
pio run -t upload

# esptool 升级（设备已烧录过完整镜像；写双 app 分区，<地址> <文件> 必须成对）
python C:\Users\yjh\.platformio\packages\tool-esptoolpy\esptool.py --chip esp32s3 --baud 1152000 write_flash 0x10000 .pio\build\esp32-s3-devkitc-1\firmware.bin 0x400000 .pio\build\esp32-s3-devkitc-1\firmware.bin

# esptool 首次烧录（全新设备 / 工厂合并镜像写到 0x0，需先执行下方 export_bins 生成）
python C:\Users\yjh\.platformio\packages\tool-esptoolpy\esptool.py --chip esp32s3 --baud 1152000 write_flash 0x0 dist\ChargingStation3.0-factory.bin

# 串口监视 (115200 baud)
pio device monitor
```

- 命令中的 `yjh` 是当前机器用户名，其他机器请替换；也可以 `pip install esptool`
  后用 `esptool` 命令替代整段 `python C:\Users\...` 路径。
- `pio run -t upload` 内部走的就是这个 esptool（上传波特率 1152000，见 `platformio.ini`）。

**⚠️ 双 OTA 分区注意：** 本设备使用双 OTA 分区表（app0@0x10000、app1@0x400000）。
经历过 OTA 升级的设备可能正运行在 **app1** 上——此时只往 app0（0x10000）写固件**不生效**
（`pio run -t upload` 就属于这种情况）。升级已 OTA 过的设备请用上面的**双 app 分区**命令
（同一个固件写两次）；首次烧录新设备则用 `dist\ChargingStation3.0-factory.bin` 合并镜像。

### 生成 BIN 固件文件

执行 `pio run --target export_bins` 可同时编译固件并导出两种发布用 BIN 文件到 `dist/` 目录：

```bash
pio run --target export_bins
```

| 产物 | 说明 | 用途 |
|---|---|---|
| `dist/ChargingStation3.0-ota.bin` | 仅应用固件 (firmware.bin) | OTA 升级、网页刷写 |
| `dist/ChargingStation3.0-factory.bin` | 合并完整镜像 (bootloader + partitions + boot_app0 + firmware) | USB 首次烧录、工厂批量烧录 |

**使用合并镜像烧录（乐鑫 Flash Download Tool / esptool，与上方命令同款可直接跑）：**

```powershell
python C:\Users\yjh\.platformio\packages\tool-esptoolpy\esptool.py --chip esp32s3 --baud 1152000 write_flash 0x0 dist\ChargingStation3.0-factory.bin
```

`scripts/export_bins.py` 通过 `platformio.ini` 中的 `extra_scripts` 注册为自定义 target，固件有改动时 `export_bins` 会自动先重新编译再导出，无需手动复制。

### 调试

在 `src/main.h` 中通过 `#define ENABLE_DEBUG 1` 控制调试输出，默认开启。

---

## 项目架构

```
ChargingStation3.0/
├── platformio.ini            # PlatformIO 项目配置
├── src/                      # 固件源码
│   ├── main.cpp/h            # 入口：setup() 初始化 + loop() 主循环
│   ├── display.cpp/h         # TFT 显示 + LVGL 初始化、背光、旋转
│   ├── gpio.cpp/h            # GPIO 引脚定义 + 开关控制 + 风扇 PWM 温控
│   ├── adc.cpp/h             # ADC 电压/温度检测 (3通道, NTC, 滑动平均)
│   ├── ina219.cpp/h          # INA219 主电源电流检测 (I2C1/Wire1)
│   ├── ina3221_service.cpp/h # INA3221 3通道电流检测 (I2C0/Wire) + RGB LED
│   ├── key.cpp/h             # 3按键输入 (LEFT/ENTER/RIGHT), LVGL indev
│   ├── lvgl_group.cpp/h      # LVGL 组/屏幕导航管理
│   ├── lvgl_event.cpp/h      # UI 事件处理器 (ui_event_* 回调实现)
│   ├── flash.cpp/h           # NVS (Preferences) 持久化存储
│   ├── variables.cpp/h       # 全局状态变量
│   ├── rgbled.cpp/h          # NeoPixel RGB LED (3颗, 功率→色相呼吸)
│   ├── wifi_service.cpp/h    # WiFi 连接 + WiFiManager 配网门户
│   ├── main_service.cpp/h    # NTP 时间同步 + 天气刷新 + NetWorker 网络工作任务（阻塞网络操作移出主循环）
│   ├── weather.cpp/h         # 和风天气 API 客户端 (JSON + gzip)
│   ├── web_server.cpp/h      # AsyncWebServer + WebSocket + REST /api/* + 嵌入式仪表盘
│   ├── mdns_service.cpp/h    # mDNS 服务 (局域网域名访问)
│   ├── discovery.cpp/h       # UDP 广播发现 (设备自动发现)
│   ├── ota_service.cpp/h     # 断点续传 OTA 固件升级 (自定义 TCP 协议, 端口 3232, 升级时屏幕显示进度)
│   └── ui/                   # SquareLine Studio 生成的 LVGL UI
│       ├── ui.c/h            # UI 主入口
│       ├── ui_events.c/h     # UI 事件桩 (实现在 lvgl_event.cpp)
│       ├── ui_helpers.c/h    # UI 辅助函数
│       ├── screens/          # 各屏幕实现
│       │   ├── ui_MainScreen.c         # 主仪表盘
│       │   ├── ui_SettingScreen.c       # 设置
│       │   ├── ui_AdvancedSettingScreen.c # 高级设置
│       │   ├── ui_WiFiScreen.c          # WiFi 配置
│       │   └── ui_WeatherScreen.c       # 天气显示
│       ├── fonts/            # 字体文件 (ASCII 16/20/32/40/56, 中文, OTA 提示专用 ui_font_OTA)
│       └── images/           # 图片资源 (天气图标等)
├── UI/                       # SquareLine Studio 工程文件
│   ├── ChargerStation.sll    # SquareLine 工程
│   ├── ChargerStation.spj    # 工程设置
│   └── assets/               # 字体源文件 (TTF + 编译产物)
├── Firmware/                 # 历史固件发布包
└── docs/                     # 文档
```

### 数据流

```
传感器 (INA219, INA3221, ADC)
    │  LVGL timers 定时读取
    ▼
全局变量 (variables.h/cpp)
    │
    ├──► LVGL UI 标签更新 (lv_label_set_text)
    ├──► WebSocket → 浏览器仪表盘实时图表
    └──► RGB LED 颜色 (功率→色相呼吸效果)

用户输入 (LEFT/ENTER/RIGHT 按键)
    │
    ▼
LVGL 输入设备 (key.cpp) → LVGL 组导航 → 事件处理器 (lvgl_event.cpp)
    │
    ├──► GPIO 开关切换 (USB-C, USB-A, 风扇)
    ├──► NVS 设置持久化 (flash.cpp)
    ├──► 屏幕切换 (lvgl_group.cpp)
    └──► WiFiManager 配网触发
```

### 主循环 (loop)

```cpp
void loop()
{
    display_task();       // LVGL GUI 渲染
    web_server_run();     // WebSocket 传感器广播 (100ms 间隔) + REST 命令队列消费
    time_server_update(); // 消费 NetWorker 结果并刷新时间/天气 UI（本身不再做阻塞网络调用）
    wificonfig();         // WiFi 配网门户处理
    mdns_service_update();   // mDNS 周期维护
    discovery_handle();      // UDP 广播发现请求处理
    ota_handle();            // 断点续传 OTA 升级处理
}
```

### 网络工作任务 (NetWorker)

阻塞式网络操作全部运行在独立的 FreeRTOS 任务 `NetWorker` 中
（`src/main_service.cpp`，setup 里由 `network_worker_start()` 创建）：

- **NTP 时间同步**：DNS 解析 + UDP 等待（时间未设置时每 5s 节流重试一次，替代旧的"每圈 forceUpdate"）
- **天气 HTTPS 抓取**：DNS/TLS/GET/读响应（弱网下可能数秒~数十秒）
- **60s 断线重连**：`WiFi.begin` + 等待（原主循环里的阻塞等待）

任务内只做纯网络 I/O、不碰 LVGL（LVGL 非线程安全）；结果通过单向
`volatile` 标志交回主循环，由 `time_server_update()` 统一刷新 UI。
网络再差，屏幕/Web 界面也不会被卡住。

---

## 网络服务

### 1. Web 控制面板

设备启动并连接 WiFi 后，浏览器访问设备 IP 或 mDNS 域名即可打开控制面板。

- 实时功率图表（主电源 + Type-C×3 + USB-A×2 + 温度，100 点滚动窗口）
- 系统开关控制（Type-C 输出、USB-A 输出、风扇、温控、充电指示灯）
- 黑暗模式切换
- WebSocket 双向通信 (端口 80，路径 `/ws`)

**WebSocket 协议：**

```json
// 客户端 → 设备：切换开关
{"action":"switch","type":"typeC32","state":true}

// 设备 → 客户端：开关状态（连接时自动发送）
{"switches":{"typeC32":true,"typeC1":true,"usbA":true,"fan":true,"fanTemp":true,"chargeLed":true}}

// 设备 → 客户端：传感器数据（100ms 间隔）
{"time":"01:23","mainPower":{"voltage":12.0,"current":1.5,"power":18.0},"group1":{...},...}
```

### 2. REST API (`/api/*`)

供第三方工具编程接入（如 DevDiscovery 插件）。**契约单一事实源：[`docs/api.md`](docs/api.md)**（字段语义、错误信封、限流、兼容策略）。

| 端点 | 方法 | 说明 |
|---|---|---|
| `/api/status` | GET | 开关状态 + 功率/温度（超集字段；`ready:false` 时数值为种子值） |
| `/api/info` | GET | 设备身份（name/model/fw/mac/ports） |
| `/api/switch` | POST | 6 路开关写（`type`+`state`，JSON 或 form 均可） |
| `/api/reboot` | POST | 重启设备（响应先完整到达，约 2s 后重启） |
| `/api/reset` | POST | 恢复出厂（擦全部 NVS，自动进配网门户，**破坏性**） |
| `/api` | GET | 路由索引 |

```bash
IP=192.168.1.100
curl -s http://$IP/api/status
curl -s http://$IP/api/info
curl -s -X POST -d 'type=fan&state=1' http://$IP/api/switch
curl -s -X POST -H 'Content-Type: application/json' -d '{"type":"fan","state":false}' http://$IP/api/switch
curl -s -X POST http://$IP/api/reboot
curl -s -X POST http://$IP/api/reset   # 破坏性：全部设置丢失，设备自动进入配网
```

注意：

- **无鉴权**（可信局域网设计决策）：写端点直接驱动最高 240W 物理输出，勿将设备暴露到不可信网络（见 `docs/api.md` 风险声明）。
- 限流：写端点 ≤5 次/s、读端点 ≤10 次/s（per 源 IP），超限返回 `429`。
- 配网门户期间端口 80 被 WiFiManager 占用，`/api/*` 离线。

### 3. mDNS 局域网域名

设备通过 mDNS 广播主机名，无需知道 IP 即可访问：

```
http://charging-station.local
```

支持系统：macOS (Bonjour 内置)、Linux (Avahi)、Windows 10+ (需安装 Bonjour 或使用 `ping charging-station.local`)

### 4. UDP 广播发现

设备在 UDP 端口 **9999** 上监听，收到任意数据包即回复设备信息。

**测试方法：**

```bash
# Linux/macOS
echo "PING" | ncat -u 255.255.255.255 9999

# Windows PowerShell
$sock = New-Object System.Net.Sockets.UdpClient
$sock.Connect("255.255.255.255", 9999)
$bytes = [Text.Encoding]::ASCII.GetBytes("PING")
$sock.Send($bytes, $bytes.Length)

# Python
import socket, json
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
sock.settimeout(3)
sock.sendto(b"PING", ("255.255.255.255", 9999))
data, addr = sock.recvfrom(1024)
print(json.loads(data))
sock.close()
```

**回复格式：**

```json
{"type":"ChargingStation","name":"多协议桌面充电站3.0","ip":"192.168.1.100","mac":"AA:BB:CC:DD:EE:FF","fw":"3.0.0","api":"http://192.168.1.100/api","docs":"https://github.com/yujianhui21/ChargingStation3.0/blob/main/docs/api.md"}
```

### 5. OTA 无线固件升级（断点续传）

OTA 使用项目自定义的断点续传协议（`src/ota_service.cpp`，TCP 端口 3232）。
WiFi 信号不稳定导致传输中断时，已写入的进度会保存到 NVS，重连后自动从断点
继续，直到完整传完，不再像传统 OTA 一样中途失败就得重头再来。

```bash
# 编译并无线上传（断点续传，连接断开会自动重连继续）
python scripts/espota_resume.py -i <设备IP地址> -f .pio/build/esp32-s3-devkitc-1/firmware.bin

# 串口监控升级进度
pio device monitor
# [OTA] 从偏移 52448 (2%) 续传
# [OTA] 进度: 43% (1051872/2429024)
# [OTA] 更新完成，即将重启
```

- 上传脚本 `scripts/espota_resume.py`：WiFi 抖动导致连接断开时自动重连并续传；
- 设备重启也不怕——NVS 中保存的进度仍然有效，下次上传同一固件（MD5 相同）
  会直接从断点继续，无需从头再传；
- 固件上传成功后设备自动切换分区并重启，无需人工干预；
- 升级期间设备屏幕显示全屏提示：「正在升级固件」+ 进度条 + 百分比 +「请勿断电」；
  断线重连时显示「连接中断，正在重连」，失败显示「升级失败」，成功重启前显示
  「升级完成，正在重启」。提示文字用自定义字体 `ui_font_OTA`
  （`UI/assets/ui_font_OTA.{bin,c,fcfg}` 为 SquareLine 管理的字体源，`src/ui/fonts/ui_font_OTA.c`
  为固件编译副本，由 `lv_font_conv` 从 `UI/assets/SarasaMonoSC-Bold.ttf` 生成）。

**注意：** 首次烧录需通过 USB 完成，之后即可通过无线 OTA 升级。

---

## WiFi 配网

配网门户（AP 热点 `ChargingStation`，IP `192.168.4.1`）**不会在连接失败时自动进入**，
触发方式只有两种：

1. **出厂重置后**：`POST /api/reset`（或网页"恢复出厂"）→ 设备擦除全部 NVS，
   重启后自动进入配网门户；
2. **手动触发**：设备未连接时，进入 设置 → WiFi 页面，点「启动无线配网」。

进入门户后：

1. 手机/电脑连接 WiFi 热点 `ChargingStation`
2. 浏览器访问 `192.168.4.1`
3. 选择目标 WiFi 并输入密码
4. 可配置：城市代码、和风天气 API Key、NTP 服务器、时区、同步间隔

注意事项：

- **ESP32-S3 只支持 2.4GHz**：5GHz-only 网络或"双频合一/智能信道"可能搜不到/连不上，
  建议单独建一个 2.4GHz-only、WPA2 的 SSID；
- 门户网络列表会**隐藏 RSSI 低于约 -90dBm 的弱信号网络**（`setMinimumSignalQuality(20)`），
  列表里没有你的路由器时先移近路由器；
- 门户 3 分钟无客户端连接自动关闭；保存凭据后若 20s 内未连上会提示"连接失败"，
  可重新配网或等自动重连（断线后每 60s 由 NetWorker 任务自动重试，见上文）。

---

## 天气显示

使用和风天气 (QWeather) API，在 WeatherScreen 显示实时天气、温度、湿度。

配置项（通过 WiFiManager 配网页面设置）：
- `CityCode` — 城市代码 (默认 `101280101`)
- `qWeatherKey` — 和风天气 API Key
- `qWeatherApiHost` — API 主机 (免费用户 `devapi.qweather.com`)

---

## 依赖库

| 库 | 版本 | 用途 |
|---|---|---|
| lvgl | 8.3.11 | GUI 框架 |
| TFT_eSPI | ^2.5.43 | TFT 显示驱动 |
| Adafruit INA219 | ^1.2.3 | 电流传感器 |
| ArduinoJson | ^7.3.1 | JSON 解析 |
| NTPClient | ^3.2.1 | NTP 时间同步 |
| ArduinoUZlib | ^1.0.2 | Gzip 解压 (天气) |
| WiFiManager | ^2.0.17 | 配网门户 |
| INA3221 | ^0.4.1 | 3通道电流传感器 |
| ESPAsyncWebServer | ^3.7.6 | 异步 Web 服务 |
| AsyncTCP | ^3.3.8 | 异步 TCP |
| Adafruit NeoPixel | (bundled) | RGB LED |
| ESPmDNS | (built-in) | mDNS 服务 |
| 自定义 OTA (esp_ota_ops) | (built-in) | 断点续传无线升级 |
| WiFiUdp | (built-in) | UDP 通信 |

---

## 固件发布

预编译固件位于 `Firmware/` 目录：

- `桌面充电站3.0固件 - 25.4.26.zip`
- `桌面充电站3.0固件 - 25.6.2.zip`
- `桌面充电站3.0固件 - 25.7.15 - 增加屏幕旋转，优化显示效果，删掉休眠功能，优化温控逻辑.zip`

---

## 许可证

CERN-OHL-P v2 — 任何形式的使用、研究、修改、共享和分发硬件设计及基于这些设计的产品请遵守开源协议。
