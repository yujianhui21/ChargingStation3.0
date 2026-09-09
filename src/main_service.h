#ifndef _MAIN_SERVICE_H_
#define _MAIN_SERVICE_H_

#include <Arduino.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include <variables.h>
#include <display.h>
#include <weather.h>
#include <gpio.h>
#include <lvgl.h>
#include "ui/ui.h"

void time_server_init(const char* poolServerName, long timeOffset, float updateInterval);
void time_server_setting(const char* poolServerName, long timeOffset, float updateInterval);
void time_server_setsynctime(float updateInterval);
void time_server_refresh(lv_timer_t *timer);
void time_server_update();
void time_server_reconnect();

// 启动网络工作任务（NetWorker）：NTP 同步、天气 HTTPS 抓取、60s 断线重连
// 等阻塞式网络操作全部在该任务内执行，Arduino 主循环（LVGL/Web/按键）不再被阻塞。
// 必须在 setup() 中、weather_init() 之后调用。
void network_worker_start();

void weather_init(String apiKey, String location, String ApiHost);
// 纯网络抓取（NetWorker 任务上下文调用，允许阻塞）；成功返回 true
bool weather_update();
// 天气 UI 刷新（仅主循环调用，LVGL 线程安全约束）
void weather_apply_ui();
void weather_request_refresh();

#endif
