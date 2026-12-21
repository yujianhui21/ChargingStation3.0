#ifndef _VARIABLES_H
#define _VARIABLES_H

#include <Arduino.h>
#include <lvgl.h>

// 固件版本（docs/api.md v1.0 契约：/api/info 与 UDP 发现响应的唯一版本来源，勿硬编码他处）。
// 放在 variables.h 而非 main.h：web_server.cpp 刻意不 include main.h（HTTP 枚举冲突）。
#define FIRMWARE_VERSION "3.0.0"
//ADVANCED SETTING//
extern float voltage0_adc;
extern float voltage1_adc;
extern float temperature_adc;
extern bool tempcontrol_fan;
extern bool led_enabled; //全局变量控制所有LED灯的开关状态
extern bool ntc_fault;   //NTC 温度采样故障标志（电压越界/换算非法）：故障时温控按安全档全速
//SEETING SCREEN//
extern uint8_t brightness;
extern uint8_t rotation;
extern bool fan_switch;
extern uint8_t free_space;
//MAIN SCREEN//
extern bool USBC32_Switch;
extern bool USBC1_Switch;
extern bool USBA_Switch;
//FOR WEB AND WEATHER//
extern uint16_t UpdateWeater_Time;
extern String CityCode;
extern String qWeather_Key;
extern String qWeather_ApiHost;
extern uint8_t TimeZone;
extern float SyncTime;
extern String NTPServer;
struct config_type
{
    char sta_ssid[32];
    char sta_pwd[64];
};
extern config_type wifisetting;
extern bool wificonfig_flag;
// 传感器首次采样完成标志：true 前 /api/status 的 powerW/temperatureC 为种子值（契约 ready 字段）
extern bool sensors_ready;
// 两路传感器各自的首采样标志（ina219 与 adc 都完成且 ina219 健康才置 ready，审查 L4）
extern bool ina219_sampled;
extern bool adc_sampled;

#endif
