#include <main_service.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// 定义于 wifi_service.cpp：门户保存凭据后"等待连接"状态查询。
// 此处仅前置声明，避免引入 wifi_service.h（连带 WebServer.h 的 HTTP_* 枚举
// 与 ESPAsyncWebServer 冲突，见 web_server.cpp 顶部注释）。
bool wifiSavedPending();

// 定义于 mdns_service.cpp / discovery.cpp / ota_service.cpp：断线重连成功后补启动。
// 同样只前置声明，避免头文件链引入 WebServer.h 枚举冲突。
void mdns_service_init();
void discovery_init();
void ota_init();
void web_server_start();   // 定义于 web_server.cpp：恢复/确认 HTTP 服务监听（AsyncServer::begin 幂等）

WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP);
Weather weather;

lv_timer_t* NTP_timer = NULL;
lv_timer_t* NTP_Update_timer = NULL;

// ===================== 网络工作任务 NetWorker =====================
// NTP 时间同步（DNS 解析 + 1s UDP 等待）与天气 HTTPS 抓取（DNS/TLS/GET/读响应）
// 都是阻塞式网络操作，弱网下可达数秒~数十秒。原实现直接在 Arduino 主循环
// （loop 任务）里执行，导致：
//   - 时间未设置前"每个循环都 forceUpdate"：主循环被拉到 1~15s/圈，LVGL 几乎不刷新 → 屏幕卡死
//   - 首次取到时间后同步阻塞拉天气：屏幕冻结 10~60s
//   - 断线后每 60s 一次 WiFi.begin + 5s 忙等：主循环停摆
// 现将其移入独立 FreeRTOS 任务：
//   - 任务内只做"纯网络 I/O"，不碰任何 lv_* 调用（LVGL 非线程安全）；
//   - 通过 volatile 标志把结果交回主循环，UI 更新全部仍在主循环执行。
//
// 方向性标志（各自仅单侧写、对侧消费，无竞态）：
//   worker → main : s_wifi_reconnected / s_ntp_updated / s_weather_updated
//   main → worker : s_weather_request_seq（序号计数器，worker 比对差值消费；
//                  原 bool 标志在"worker 读到 true 之后、清零之前 main 再次置位"
//                  的交错下会丢失请求，计数序号无此窗口）
//                  写入方：主循环（lvgl_event/WS 经 weather_request_refresh）；
//                  32 位对齐读写在 ESP32 上原子。

static TaskHandle_t s_netTask = NULL;
static volatile bool s_wifi_reconnected = false; // worker: 60s 断线重连刚成功
static volatile bool s_ntp_updated = false;      // worker: NTP 刚成功取到时间
static volatile bool s_weather_updated = false;  // worker: 天气抓取成功，待主循环刷 UI
static volatile uint32_t s_weather_request_seq = 0; // 主循环/网页: 请求 worker 抓取天气（递增序号）
static uint32_t s_weather_last_seq = 0;              // worker 私有: 已处理的最新序号

// NTP 服务器名固定缓冲：NTPClient::setPoolServerName 只保存 const char* 指针，
// 直接传 NTPServer.c_str() 会在 String 重新赋值后悬垂（worker 下次 DNS 用到已释放内存）。
static char s_ntpHost[64] = "pool.ntp.org";

// NTP 重试节流：时间未设置时，旧实现"每个循环都 forceUpdate"（每轮 DNS 阻塞 + 1s 忙等）。
// worker 内至少间隔 5s 再试一次，避免弱网下 DNS 风暴。
static unsigned long s_lastNtpAttempt = 0;
// 断线 60s 重连计时（原 time_server_update 的 reconnect_wifi_timer，随重连逻辑移入 worker）
static unsigned long s_reconnectTimer = 0;

static void netWorkerTask(void *pvParameters)
{
    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(500));

        // 配网期间（门户运行 / 保存凭据后等待连接）WiFi.begin 由 wificonfig() 专属管理，worker 让路
        if (wificonfig_flag || wifiSavedPending())
        {
            continue;
        }

        if (WiFi.status() == WL_CONNECTED)
        {
            s_reconnectTimer = millis();

            // ---- NTP（阻塞点 1：DNS + 1s UDP 等待，现在只卡 worker） ----
            if (timeClient.isTimeSet())
            {
                // 时间已设置：update() 仅在到达 SyncTime 间隔时返回 true
                if (timeClient.update())
                {
                    s_ntp_updated = true;
                }
            }
            else if (millis() - s_lastNtpAttempt >= 5000)
            {
                s_lastNtpAttempt = millis();
                if (timeClient.update())
                {
                    s_ntp_updated = true;
                }
            }

            // ---- 天气抓取（阻塞点 2：HTTPS DNS/TLS/GET/读响应，现在只卡 worker） ----
            if (s_weather_request_seq != s_weather_last_seq)
            {
                s_weather_last_seq = s_weather_request_seq;
                if (weather_update())
                {
                    s_weather_updated = true;
                }
            }
        }
        else
        {
            // ---- 60s 断线重连（阻塞点 3：原主循环 WiFi.begin + 5s 忙等，现在只卡 worker） ----
            if (millis() - s_reconnectTimer > 60000)
            {
                s_reconnectTimer = millis();
                WiFi.begin(wifisetting.sta_ssid, wifisetting.sta_pwd);
                unsigned long waitStart = millis();
                bool ok = false;
                while (millis() - waitStart < 5000)
                {
                    if (WiFi.status() == WL_CONNECTED)
                    {
                        ok = true;
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(50));
                }
                if (ok)
                {
                    s_wifi_reconnected = true;
                    // 对齐旧行为：重连成功后强制同步一次时间 + 请求一次天气刷新
                    if (timeClient.forceUpdate())
                    {
                        s_ntp_updated = true;
                    }
                    s_weather_request_seq++;   //请求一次天气刷新（worker 自己消费）
                }
                else
                {
                    WiFi.disconnect();
                }
            }
        }
    }
}

void network_worker_start()
{
    if (s_netTask != NULL)
    {
        return;  // 已启动
    }
    // 栈 8KB（与 loopTask 同规格：HTTPClient/TLS 此前一直在 loopTask 上运行验证）
    // 优先级低于 loopTask：worker 阻塞在网络调用时，loopTask（LVGL/Web/按键）随时可抢占，界面不卡
    xTaskCreate(netWorkerTask, "NetWorker", 8192, NULL, tskIDLE_PRIORITY + 2, &s_netTask);
}

// ===================== 时间服务（主循环侧，只做 LVGL UI 与标志消费） =====================

void time_server_init(const char* poolServerName, long timeOffset, float updateInterval)
{
    strlcpy(s_ntpHost, poolServerName, sizeof(s_ntpHost));
    timeClient.setPoolServerName(s_ntpHost);
    timeClient.setTimeOffset(timeOffset * 3600);
    timeClient.setUpdateInterval(updateInterval * 3600000);
    timeClient.begin();
    NTP_timer = lv_timer_create(time_server_refresh, 500, NULL);
}

void time_server_setting(const char* poolServerName, long timeOffset, float updateInterval)
{
    strlcpy(s_ntpHost, poolServerName, sizeof(s_ntpHost));
    timeClient.setPoolServerName(s_ntpHost);
    timeClient.setTimeOffset(timeOffset * 3600);
    timeClient.setUpdateInterval(updateInterval * 3600000);
}

void time_server_setsynctime(float updateInterval)
{
    timeClient.setUpdateInterval(updateInterval * 3600000);
}

uint8_t hour, minute, second, week;
// 从已同步的 NTP 时间统一刷新时钟/星期/WiFi 页 TIME 标签（仅主循环调用）。
// ui_SYNCTIME 原来只在 s_ntp_updated 瞬间写一次，断线分支改成 00:00:00 后，
// 驱动自动重连或后续 NTP 未立即成功时会长期保留 00:00:00（真机反馈）。
static void update_time_ui_from_client(bool update_wifi_time = true)
{
    if (!timeClient.isTimeSet()) return;
    week = timeClient.getDay();
    hour = timeClient.getHours();
    minute = timeClient.getMinutes();
    second = timeClient.getSeconds();

    lv_label_set_text_fmt(ui_WHour, "%02d", hour);
    lv_label_set_text_fmt(ui_WMinute, "%02d", minute);
    lv_label_set_text_fmt(ui_WSecond, "%02d", second);
    if (update_wifi_time)
    {
        lv_label_set_text_fmt(ui_SYNCTIME, "%02d:%02d:%02d", hour, minute, second);
    }

    switch (week)
    {
    case 0: lv_label_set_text(ui_Week, "周日"); break;
    case 1: lv_label_set_text(ui_Week, "周一"); break;
    case 2: lv_label_set_text(ui_Week, "周二"); break;
    case 3: lv_label_set_text(ui_Week, "周三"); break;
    case 4: lv_label_set_text(ui_Week, "周四"); break;
    case 5: lv_label_set_text(ui_Week, "周五"); break;
    case 6: lv_label_set_text(ui_Week, "周六"); break;
    }
}

void time_server_refresh(lv_timer_t *timer)
{
    // 离线时跳过 ui_SYNCTIME：断线分支固定显示 00:00:00，若这里仍每 500ms
    // 用缓存时间覆盖会造成 00:00:00 ↔ 旧时间 来回闪烁；在线时 WiFi 页 TIME 随
    // 秒走时，重连后由 sync_wifi_connected_ui() 恢复显示
    update_time_ui_from_client(WiFi.status() == WL_CONNECTED);
}

// WiFi 页显示自愈：只看实际连接状态与当前标签是否一致，不依赖"由谁重连"。
// 真机问题：夜间/路由器重启导致短时断线时，断线分支把页面写成
// "未连接/NONE/NONE/00:00:00"；ESP32 WiFi 驱动在后台 setAutoReconnect 成功时
// 不走 NetWorker 的 s_wifi_reconnected 分支，原在线分支不会恢复这些标签，
// 于是后台可访问但屏幕一直显示未连接。本函数在在线分支持续校验并修复。
static bool s_wifi_ui_connected = false;

static void sync_wifi_connected_ui()
{
    String ssid = WiFi.SSID();
    String ip = WiFi.localIP().toString();
    const char *statusText = lv_label_get_text(ui_WIFIStatus);
    const char *ssidText = lv_label_get_text(ui_SSID);
    const char *ipText = lv_label_get_text(ui_IPADDR);
    const char *startText = lv_label_get_text(ui_TextWIFIStart);
    bool stale = statusText == nullptr || strcmp(statusText, "已连接") != 0
              || ssidText == nullptr || strcmp(ssidText, ssid.c_str()) != 0
              || ipText == nullptr || strcmp(ipText, ip.c_str()) != 0
              || startText == nullptr || strcmp(startText, "更新天气时间") != 0;
    if (!stale)
    {
        s_wifi_ui_connected = true;
        return;
    }

    bool recovered = !s_wifi_ui_connected;
    lv_label_set_text(ui_WIFIStatus, "已连接");
    lv_label_set_text(ui_TextWIFIStart, "更新天气时间");
    lv_label_set_text(ui_SSID, ssid.c_str());
    lv_label_set_text(ui_IPADDR, ip.c_str());
    lv_img_set_src(ui_ImageWiFi, &ui_img_593743026);
    s_wifi_ui_connected = true;

    if (recovered)
    {
        // 先恢复 TIME（NTP 时间仍有效时立即结束 00:00:00；未同步则由 NetWorker 重试）
        update_time_ui_from_client();
        // 恢复 HTTP 服务：门户/自动重连恢复路径若只补 mDNS/UDP/OTA 而漏了
        // web_server_start，会出现设备能 ping、OTA 3232 可连、80 拒绝连接。
        // AsyncServer::begin 幂等；若门户刚停止导致本次绑定失败，下面周期性确认会重试。
        web_server_start();
        // 网络服务 init 幂等：补齐 setup 时 WiFi 未连接而跳过的 mDNS/UDP/OTA；
        // 自动重连同样需要一次天气刷新（原 NetWorker 重连路径才触发）
        mdns_service_init();
        discovery_init();
        ota_init();
        weather_request_refresh();
        Serial.printf("[WiFi] 检测到已连接，界面恢复: %s (%s)\n", ssid.c_str(), ip.c_str());
    }
}

int reconnect_ui_timer = 0;
void time_server_update()
{
    // 配网期间跳过 WiFi 状态 UI 更新与自动重连，
    // 避免覆盖配置门户的"请连接至热点"界面、或干扰门户工作
    if (wificonfig_flag == true)
    {
        // 门户期间 WiFi 页由 wificonfig() 显示热点占位；置 false 使门户结束/超时后
        // 在线分支能重新核对并恢复真实连接信息
        s_wifi_ui_connected = false;
        return;
    }

    if(WiFi.status() == WL_CONNECTED)
    {
        reconnect_ui_timer = millis();

        // ===== 消费 NetWorker 任务通知（LVGL 非线程安全，所有 lv_* 调用留在主循环） =====

        // 断线恢复的界面刷新：不再只由 worker 的 s_wifi_reconnected 触发。
        // WiFi 驱动 setAutoReconnect(true) 的后台重连不会置该标志，必须按实际
        // WiFi.status 与标签差异自愈（真机夜间断线恢复后仍显示未连接的直接原因）
        bool reconnect_event = s_wifi_reconnected;
        if (reconnect_event) s_wifi_reconnected = false;   // 消费 worker 事件
        // 每 500ms 做一次自愈核验（worker 重连事件立即触发）：sync 内会创建
        // SSID/IP String，若每圈主循环都调用会造成无谓堆分配/碎片
        static unsigned long last_wifi_ui_check = 0;
        unsigned long now_ui = millis();
        if (reconnect_event || last_wifi_ui_check == 0 || now_ui - last_wifi_ui_check >= 500)
        {
            last_wifi_ui_check = now_ui;
            sync_wifi_connected_ui();
        }
        // 周期性确认 HTTP 服务仍在监听（门户结束时 WiFiManager 服务器释放端口
        // 与 web_server_start 存在竞争，首次 bind 可能失败；AsyncServer::begin
        // 在已启动时直接返回，开销极小）。门户期间 time_server_update 提前 return，
        // 不会在这里抢占 80 端口。
        static unsigned long last_web_check = 0;
        if (millis() - last_web_check >= 1000)
        {
            last_web_check = millis();
            web_server_start();
        }

        // NTP 刚成功取到时间 → 更新时间显示，并请求一次天气抓取
        if (s_ntp_updated)
        {
            s_ntp_updated = false;
            update_time_ui_from_client();
            s_weather_request_seq++;   //NTP 成功后请求一次天气刷新（worker 消费）
        }

        // 天气抓取完成 → 刷新天气界面
        if (s_weather_updated)
        {
            s_weather_updated = false;
            weather_apply_ui();
        }

        // （天气刷新请求已改为 s_weather_request_seq 序号机制，由 worker 直接消费，
        //   此处不再需要 weather_refresh_flag 中转）
    }
    else
    {
        // 一检测到断线就标记界面未连接：即使随后驱动自动重连成功（<1s 抖动不写
        // 断线占位），在线分支也会重新核验真实状态
        s_wifi_ui_connected = false;
        if(millis() - reconnect_ui_timer > 1000)
        {
            lv_label_set_text(ui_WIFIStatus, "未连接");
            lv_label_set_text(ui_SSID, "NONE");
            lv_label_set_text(ui_IPADDR, "NONE");
            lv_label_set_text(ui_SYNCTIME, "00:00:00");
            lv_label_set_text(ui_TextWIFIStart, "启动无线配网");
            lv_img_set_src(ui_ImageWiFi, &ui_img_1338783594);
    
            extern const lv_img_dsc_t* get_weather_icon(int code);
            const lv_img_dsc_t* weather_icon = get_weather_icon(999);
          
            lv_img_set_src(ui_WeatherICON, weather_icon);
            lv_label_set_text(ui_Temperature, "000℃");
            lv_label_set_text(ui_Humidity, "000%");
            lv_label_set_text(ui_WeatherCHN, weather.getWeatherText().c_str());
    
            if(timeClient.isTimeSet() == false)
            {
                lv_label_set_text(ui_Week, "错误");
            }
            lv_label_set_text(ui_WeatherCHN, "错误");
            reconnect_ui_timer = millis();
        }

        // 断线重连（WiFi.begin + 5s 等待）已移入 NetWorker 任务，主循环不再阻塞
    }
}

// ===================== 天气（拆分：网络抓取 / UI 刷新） =====================

void weather_init(String apiKey, String location, String ApiHost)
{
    weather.SetApi(apiKey);
    weather.SetLocation(location);
    weather.SetApiHost(ApiHost);
}

// 纯网络抓取：仅在 NetWorker 任务上下文调用（允许阻塞，主循环不受影响）。
// 成功返回 true；主循环随后通过 s_weather_updated → weather_apply_ui() 刷新界面。
bool weather_update()
{
    if (qWeather_Key.length() > 0 && qWeather_ApiHost.length() > 0)
    {
        return weather.updateWeather();
    }
    return false;
}

// 天气 UI 刷新：仅在主循环调用（LVGL 线程安全约束）。
void weather_apply_ui()
{
    int weatherCode = weather.getWeather();

    extern const lv_img_dsc_t* get_weather_icon(int code);
    const lv_img_dsc_t* weather_icon = get_weather_icon(weatherCode);

    lv_img_set_src(ui_WeatherICON, weather_icon);
    lv_label_set_text_fmt(ui_Temperature, "%03d℃", weather.getTemp());
    lv_label_set_text_fmt(ui_Humidity, "%03d%%", weather.getHumidity());
    lv_label_set_text(ui_WeatherCHN, weather.getWeatherText().c_str());
}

// 请求立即刷新天气（网页保存配置 / WiFi 按钮"更新天气时间"）。
// 递增序号即可：worker 每轮比对序号差值消费，多写方（主循环/WS 任务）无丢失窗口。
void weather_request_refresh()
{
    s_weather_request_seq++;
}

const lv_img_dsc_t* get_weather_icon(int code)
{
    // 根据天气代码返回对应的图标指针
    switch(code) {
    case 100: return &ui_img_100_png;
    case 101: return &ui_img_101_png;
    case 102: return &ui_img_102_png;
    case 103: return &ui_img_103_png;
    case 104: return &ui_img_104_png;
    case 150: return &ui_img_150_png;
    case 151: return &ui_img_151_png;
    case 152: return &ui_img_152_png;
    case 153: return &ui_img_153_png;
    case 300: return &ui_img_300_png;
    case 301: return &ui_img_301_png;
    case 302: return &ui_img_302_png;
    case 303: return &ui_img_303_png;
    case 304: return &ui_img_304_png;
    case 305: return &ui_img_305_png;
    case 306: return &ui_img_306_png;
    case 307: return &ui_img_307_png;
    case 308: return &ui_img_308_png;
    case 309: return &ui_img_309_png;
    case 310: return &ui_img_310_png;
    case 311: return &ui_img_311_png;
    case 312: return &ui_img_312_png;
    case 313: return &ui_img_313_png;
    case 314: return &ui_img_314_png;
    case 315: return &ui_img_315_png;
    case 316: return &ui_img_316_png;
    case 317: return &ui_img_317_png;
    case 318: return &ui_img_318_png;
    case 350: return &ui_img_350_png;
    case 351: return &ui_img_351_png;
    case 399: return &ui_img_399_png;
    case 400: return &ui_img_400_png;
    case 401: return &ui_img_401_png;
    case 402: return &ui_img_402_png;
    case 403: return &ui_img_403_png;
    case 404: return &ui_img_404_png;
    case 405: return &ui_img_405_png;
    case 406: return &ui_img_406_png;
    case 407: return &ui_img_407_png;
    case 408: return &ui_img_408_png;
    case 409: return &ui_img_409_png;
    case 410: return &ui_img_410_png;
    case 456: return &ui_img_456_png;
    case 457: return &ui_img_457_png;
    case 499: return &ui_img_499_png;
    case 500: return &ui_img_500_png;
    case 501: return &ui_img_501_png;
    case 502: return &ui_img_502_png;
    case 503: return &ui_img_503_png;
    case 504: return &ui_img_504_png;
    case 507: return &ui_img_507_png;
    case 508: return &ui_img_508_png;
    case 509: return &ui_img_509_png;
    case 510: return &ui_img_510_png;
    case 511: return &ui_img_511_png;
    case 512: return &ui_img_512_png;
    case 513: return &ui_img_513_png;
    case 514: return &ui_img_514_png;
    case 515: return &ui_img_515_png;
    case 900: return &ui_img_900_png;
    case 901: return &ui_img_901_png;
    case 999: return &ui_img_999_png;
    default: return &ui_img_999_png; // 默认天气图标
    }
}
