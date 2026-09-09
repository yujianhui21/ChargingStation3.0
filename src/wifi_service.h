#ifndef _WIFI_SERVICE_H
#define _WIFI_SERVICE_H

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiManager.h>
#include <esp_wifi.h>

#include <variables.h>
#include <main_service.h>
#include <display.h>
#include <lvgl_group.h>
#include <gpio.h>
#include <flash.h>
#include <lvgl.h>
#include <ui/ui.h>

void Webconfig();
void saveParamCallback();

void wificonfig();
void wificonnect();
void wifireset();

// 门户保存凭据后"等待连接"状态是否进行中（NetWorker 任务据此让路）
bool wifiSavedPending();

#endif