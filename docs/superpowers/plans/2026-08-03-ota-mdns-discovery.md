# OTA 升级 + UDP 广播发现 + mDNS 实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 参考 CSPS-Web 项目的实现，为 ChargingStation3.0 添加 ArduinoOTA 固件升级、UDP 广播设备发现（端口 9999）和 mDNS 局域网域名访问（`http://charging-station.local`）三个网络服务。

**Architecture:** 每个服务独立为一个模块文件（`src/ota_service.cpp/h`、`src/discovery.cpp/h`、`src/mdns_service.cpp/h`），在 `main.cpp` 的 `setup()` 中 WiFi 连接成功后初始化，在 `loop()` 中调用各自的周期性处理函数。OTA 使用 ESP32 Arduino 核心自带的 `ArduinoOTA` 库，UDP 发现复用 `WiFiUdp`（与 NTP 的 `ntpUDP` 实例分离），mDNS 使用 ESP32 的 `ESPmDNS` 库。三个库均为 ESP32 Arduino 框架内置，无需额外 lib_deps。

**Tech Stack:** ESP32-S3, Arduino framework, PlatformIO, ArduinoOTA (built-in), ESPmDNS (built-in), WiFiUdp (built-in)

**参考项目:** `D:\Project\AI-Project\hardware_projects\csps_esphome_code（Ver3.0）\CSPS-Web\src\main.cpp`

## Global Constraints

- ESP32-S3 平台，Arduino 框架，PlatformIO 构建系统
- 固件分区使用 `max_app_8MB.csv`（8MB app 分区，足够 OTA 双分区）
- 设备 mDNS 主机名: `charging-station`（可通过 `http://charging-station.local` 访问）
- UDP 发现端口: `9999`，与 CSPS-Web 项目保持一致
- UDP 发现回复 JSON: `{"name":"多协议桌面充电站3.0","ip":"<IP>","mac":"<MAC>"}`
- OTA 主机名: `charging-station`（与 mDNS 一致）
- 遵循项目现有代码风格：中文注释、`xxx_init()` 初始化函数命名、`extern` 全局变量模式
- `lib_deps` 中无需添加新依赖（三个库均为 ESP32 Arduino 框架内置）

---

### Task 1: 添加 platformio.ini OTA 上传配置

**Files:**
- Modify: `platformio.ini`

**Interfaces:**
- Produces: `upload_protocol = espota` 配置，使得 `pio run --target upload` 可通过网络 OTA 上传固件

- [ ] **Step 1: 在 platformio.ini 的 `[env:esp32-s3-devkitc-1]` 段末尾添加 OTA 上传配置**

打开 `platformio.ini`，在文件末尾追加以下行：

```ini
; OTA 上传配置 (使用 --upload-port <设备IP> 进行无线烧录)
upload_protocol = espota
upload_port = 192.168.1.100
; 实际使用时覆盖: pio run --target upload --upload-port <实际IP>
```

- [ ] **Step 2: 验证 platformio.ini 语法正确**

运行: `pio run --target clean`（仅验证配置解析，不编译）
预期: PlatformIO 正常解析配置，无错误。

- [ ] **Step 3: Commit**

```bash
git add platformio.ini
git commit -m "feat: 添加 OTA 上传配置到 platformio.ini"
```

---

### Task 2: 创建 mDNS 服务模块

**Files:**
- Create: `src/mdns_service.h`
- Create: `src/mdns_service.cpp`

**Interfaces:**
- Consumes: WiFi 已连接（`WiFi.status() == WL_CONNECTED`）
- Produces:
  - `void mdns_init()` — 初始化 mDNS，注册主机名 `charging-station` 和 HTTP 服务
  - `void mdns_update()` — mDNS 周期性维护，需在 `loop()` 中调用

- [ ] **Step 1: 创建 `src/mdns_service.h`**

```cpp
#ifndef _MDNS_SERVICE_H
#define _MDNS_SERVICE_H

#include <Arduino.h>
#include <ESPmDNS.h>

/**
 * @brief 初始化 mDNS 服务
 * 
 * 注册主机名为 charging-station，使设备可通过
 * http://charging-station.local 直接访问。
 * 需在 WiFi 连接成功后调用。
 */
void mdns_init();

/**
 * @brief mDNS 周期性维护
 * 
 * 处理 mDNS 查询请求，需在主循环中频繁调用。
 */
void mdns_update();

#endif
```

- [ ] **Step 2: 创建 `src/mdns_service.cpp`**

```cpp
#include <mdns_service.h>
#include <WiFi.h>

void mdns_init()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        Serial.println(F("[mDNS] WiFi 未连接，跳过初始化"));
        return;
    }

    if (MDNS.begin("charging-station"))
    {
        MDNS.addService("http", "tcp", 80);
        Serial.println(F("[mDNS] charging-station.local 已就绪"));
        Serial.println(F("[mDNS] HTTP 服务已注册 (端口 80)"));
    }
    else
    {
        Serial.println(F("[mDNS] 启动失败"));
    }
}

void mdns_update()
{
    // MDNS.update() 是空操作（ESP32 核心在后台处理 mDNS），
    // 保留此接口以便将来扩展
}
```

> **ESP32 注意:** ESP32 的 `ESPmDNS` 库在后台通过 FreeRTOS 任务处理 mDNS 查询，`MDNS.update()` 实际上不需要主动调用（与 ESP8266 不同）。但保留此接口以保持 API 一致性和兼容性。

- [ ] **Step 3: Commit**

```bash
git add src/mdns_service.h src/mdns_service.cpp
git commit -m "feat: 添加 mDNS 服务模块"
```

---

### Task 3: 创建 UDP 广播发现模块

**Files:**
- Create: `src/discovery.h`
- Create: `src/discovery.cpp`

**Interfaces:**
- Consumes: WiFi 已连接
- Produces:
  - `void discovery_init()` — 启动 UDP 监听（端口 9999）
  - `void discovery_handle()` — 处理 UDP 广播请求并回复设备信息，需在 `loop()` 中调用

- [ ] **Step 1: 创建 `src/discovery.h`**

```cpp
#ifndef _DISCOVERY_H
#define _DISCOVERY_H

#include <Arduino.h>
#include <WiFiUdp.h>

/** UDP 广播发现端口（与 CSPS-Web 项目保持一致） */
#define DISCOVERY_PORT 9999

/**
 * @brief 初始化 UDP 广播发现服务
 * 
 * 在 DISCOVERY_PORT (9999) 上启动 UDP 监听。
 * 需在 WiFi 连接成功后调用。
 */
void discovery_init();

/**
 * @brief 处理 UDP 广播发现请求
 * 
 * 收到任意 UDP 数据包后，回复包含设备名称、IP 和 MAC 的 JSON。
 * 需在主循环中频繁调用。
 */
void discovery_handle();

#endif
```

- [ ] **Step 2: 创建 `src/discovery.cpp`**

```cpp
#include <discovery.h>
#include <WiFi.h>

static WiFiUDP udpDiscovery;  // 独立于 NTP 的 UDP 实例

void discovery_init()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        Serial.println(F("[发现] WiFi 未连接，跳过初始化"));
        return;
    }

    udpDiscovery.begin(DISCOVERY_PORT);
    Serial.printf("[发现] UDP 广播已启动 (端口 %d)\n", DISCOVERY_PORT);
}

void discovery_handle()
{
    // 解析所有待处理的 UDP 数据包
    while (udpDiscovery.parsePacket())
    {
        char buf[256];
        int len = udpDiscovery.read(buf, sizeof(buf) - 1);
        if (len > 0)
        {
            buf[len] = '\0';
        }
        else
        {
            continue;
        }

        // 收到任意广播即回复设备信息
        String ip = WiFi.localIP().toString();
        String mac = WiFi.macAddress();
        String json = "{\"name\":\"多协议桌面充电站3.0\",\"ip\":\"" + ip
                    + "\",\"mac\":\"" + mac + "\"}";

        udpDiscovery.beginPacket(udpDiscovery.remoteIP(), udpDiscovery.remotePort());
        udpDiscovery.print(json);
        udpDiscovery.endPacket();

        Serial.printf("[发现] 回复 %s → %s\n",
                      json.c_str(),
                      udpDiscovery.remoteIP().toString().c_str());
    }
}
```

- [ ] **Step 3: Commit**

```bash
git add src/discovery.h src/discovery.cpp
git commit -m "feat: 添加 UDP 广播发现模块"
```

---

### Task 4: 创建 OTA 升级服务模块

**Files:**
- Create: `src/ota_service.h`
- Create: `src/ota_service.cpp`

**Interfaces:**
- Consumes: WiFi 已连接
- Produces:
  - `void ota_init()` — 初始化 ArduinoOTA，设置主机名和回调
  - `void ota_handle()` — 处理 OTA 升级请求，需在 `loop()` 中调用

- [ ] **Step 1: 创建 `src/ota_service.h`**

```cpp
#ifndef _OTA_SERVICE_H
#define _OTA_SERVICE_H

#include <Arduino.h>
#include <ArduinoOTA.h>

/**
 * @brief 初始化 ArduinoOTA 固件升级服务
 * 
 * 设置 OTA 主机名、密码（可选）和进度回调。
 * 需在 WiFi 连接成功后调用。
 * 
 * 上传方式：
 *   pio run --target upload --upload-port <设备IP>
 */
void ota_init();

/**
 * @brief 处理 OTA 升级请求
 * 
 * 需在主循环中频繁调用以响应 OTA 升级。
 */
void ota_handle();

#endif
```

- [ ] **Step 2: 创建 `src/ota_service.cpp`**

```cpp
#include <ota_service.h>

void ota_init()
{
    // 设置 OTA 主机名（与 mDNS 主机名一致）
    ArduinoOTA.setHostname("charging-station");

    // 可选：设置 OTA 密码（取消注释以启用）
    // ArduinoOTA.setPassword("admin");

    // 升级开始回调
    ArduinoOTA.onStart([]()
    {
        String type;
        if (ArduinoOTA.getCommand() == U_FLASH)
        {
            type = "固件";
        }
        else  // U_SPIFFS
        {
            type = "文件系统";
        }
        Serial.println("[OTA] 开始更新 " + type);
    });

    // 升级完成回调
    ArduinoOTA.onEnd([]()
    {
        Serial.println(F("[OTA] 更新完成"));
    });

    // 升级进度回调
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total)
    {
        Serial.printf("[OTA] 进度: %u%%\r", progress / (total / 100));
    });

    // 升级错误回调
    ArduinoOTA.onError([](ota_error_t error)
    {
        Serial.printf("[OTA] 错误[%u]: ", error);
        if (error == OTA_AUTH_ERROR)
        {
            Serial.println(F("认证失败"));
        }
        else if (error == OTA_BEGIN_ERROR)
        {
            Serial.println(F("启动失败"));
        }
        else if (error == OTA_CONNECT_ERROR)
        {
            Serial.println(F("连接失败"));
        }
        else if (error == OTA_RECEIVE_ERROR)
        {
            Serial.println(F("接收失败"));
        }
        else if (error == OTA_END_ERROR)
        {
            Serial.println(F("结束失败"));
        }
    });

    ArduinoOTA.begin();
    Serial.println(F("[OTA] 已就绪"));
    Serial.printf("[OTA] 上传命令: pio run --target upload --upload-port %s\n",
                  WiFi.localIP().toString().c_str());
}

void ota_handle()
{
    ArduinoOTA.handle();
}
```

- [ ] **Step 3: Commit**

```bash
git add src/ota_service.h src/ota_service.cpp
git commit -m "feat: 添加 OTA 固件升级服务模块"
```

---

### Task 5: 集成三个服务到 main.cpp

**Files:**
- Modify: `src/main.h`
- Modify: `src/main.cpp`

**Interfaces:**
- Consumes: `mdns_init()`, `mdns_update()`, `discovery_init()`, `discovery_handle()`, `ota_init()`, `ota_handle()`（Tasks 2-4 产出）
- Produces: 完整的系统集成，WiFi 连接后自动启动 mDNS/UDP 发现/OTA，主循环中持续处理

- [ ] **Step 1: 更新 `src/main.h`，添加三个新模块的头文件引用**

在 `src/main.h` 的 `#include <web_server.h>` 之后添加：

```cpp
#include <mdns_service.h>
#include <discovery.h>
#include <ota_service.h>
```

修改后的 `main.h` 完整内容：

```cpp
#ifndef _MAIN_H
#define _MAIN_H

#define ENABLE_DEBUG 1

#include <Arduino.h>

#include <display.h>
#include <ina219.h>
#include <ina3221_service.h>
#include <key.h>
#include <adc.h>
#include <lvgl_group.h>
#include <lvgl_event.h>
#include <variables.h>
#include <flash.h>
#include <gpio.h>
#include <wifi_service.h>
#include <main_service.h>
#include <rgbled.h>
#include <web_server.h>
#include <mdns_service.h>
#include <discovery.h>
#include <ota_service.h>

#endif
```

- [ ] **Step 2: 更新 `src/main.cpp` 的 `setup()`，在 WiFi 连接后初始化三个服务**

在 `setupWebServer();` 之后，"初始化所有开关" 之前，插入三个服务的初始化：

```cpp
    setupWebSocket();  // 初始化WebSocket
    setupWebServer();  // 初始化Web服务器

    // 初始化网络服务（WiFi 已连接）
    mdns_init();       // mDNS: charging-station.local
    discovery_init();  // UDP 广播发现 (端口 9999)
    ota_init();        // ArduinoOTA 固件升级
    
    // 初始化所有开关
```

- [ ] **Step 3: 更新 `src/main.cpp` 的 `loop()`，添加三个服务的周期性调用**

修改 `loop()` 函数：

```cpp
void loop()
{
    display_task();       /* let the GUI do its work */
    web_server_run();     /* let the web server do its work */
    time_server_update(); /* let the time server do its work */
    wificonfig();         /* handle WiFi configuration */
    mdns_update();        /* mDNS 周期维护 */
    discovery_handle();   /* UDP 广播发现处理 */
    ota_handle();         /* OTA 升级处理 */
}
```

- [ ] **Step 4: 验证编译**

运行: `pio run`
预期: 编译成功，无错误和警告。

- [ ] **Step 5: Commit**

```bash
git add src/main.h src/main.cpp
git commit -m "feat: 集成 mDNS、UDP 发现和 OTA 服务到主程序"
```

---

## 验证测试方法

完成所有 Task 后，执行以下步骤验证三个功能：

### mDNS 验证
1. 烧录固件后，设备连接 WiFi
2. 在同一局域网的电脑上 ping `charging-station.local`
3. 浏览器访问 `http://charging-station.local`，应显示充电站 Web 控制面板

### UDP 广播发现验证
1. 确保设备和测试电脑在同一局域网
2. 使用 Python 脚本测试（参考 CSPS-Web 的 `discover.py`）：
```python
import socket, json
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
sock.settimeout(3)
sock.sendto(b"PING", ("255.255.255.255", 9999))
data, addr = sock.recvfrom(1024)
print(json.loads(data))  # 预期: {"name":"多协议桌面充电站3.0","ip":"...","mac":"..."}
sock.close()
```

### OTA 验证
1. 首次通过 USB 烧录固件
2. 后续通过 OTA 无线烧录：
```bash
pio run --target upload --upload-port <设备IP地址>
```
3. 观察串口输出 `[OTA] 进度: XX%` 直至完成
4. 设备自动重启并运行新固件

---

## 架构总结

```
main.cpp
├── setup()
│   ├── ... (GPIO, Flash, Display, Sensors, Key, RGB, LVGL)
│   ├── wificonnect()           ← WiFi 连接（阻塞等待）
│   ├── ... (NTP, Weather)
│   ├── setupWebSocket()
│   ├── setupWebServer()        ← Web 服务器 (端口 80)
│   ├── mdns_init()             ★ mDNS: charging-station.local
│   ├── discovery_init()        ★ UDP 发现: 端口 9999
│   ├── ota_init()              ★ ArduinoOTA: 端口 3232
│   └── ... (开关初始化)
│
└── loop()
    ├── display_task()          ← LVGL GUI
    ├── web_server_run()        ← WebSocket 传感器广播
    ├── time_server_update()    ← NTP 时间同步
    ├── wificonfig()            ← WiFi 重配置
    ├── mdns_update()           ★ mDNS 周期维护
    ├── discovery_handle()      ★ UDP 发现请求处理
    └── ota_handle()            ★ OTA 升级处理
```
