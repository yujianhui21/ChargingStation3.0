#ifndef _WEB_SERVER_H_
#define _WEB_SERVER_H_

#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <AsyncWebSocket.h>
#include <ArduinoJson.h>
#include <Arduino.h>

#include <lvgl.h>
#include "ui/ui.h"

#include <variables.h>
#include <ina219.h>
#include <ina3221_service.h>
#include <adc.h>
#include <gpio.h>
#include <flash.h>

void setTypeC32Output(bool enabled);
void setTypeC1Output(bool enabled);
void setUSBAOutput(bool enabled);
void setFan(bool enabled);
void setFanTempControl(bool enabled);
void setChargeLed(bool enabled);
// 构建 6 键开关状态对象（WS 广播与 REST 响应共享的单一来源）
void buildSwitchesJson(JsonObject switches);
void sendSwitchStates(AsyncWebSocketClient *client = nullptr);
void sendConfig(AsyncWebSocketClient *client = nullptr);
void toggleSwitch(const String& switchType);
void setSwitch(const String& switchType, bool state);
void setAllSwitches(bool state);
void handleWebSocketMessage(void *arg, uint8_t *data, size_t len);
void onEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type,
             void *arg, uint8_t *data, size_t len);
void setupWebSocket();
void setupWebServer();
void web_server_stop();
void web_server_start();
void sendSensorData();
void web_server_run();

#endif
