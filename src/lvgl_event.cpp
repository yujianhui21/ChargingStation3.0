#include <lvgl_event.h>

void ui_event_USBC32Switch( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED &&  lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      USBC32PON( e );
      setSwitch("typeC32", true);   // setter 内部已 ON + 落盘（单一来源，审查 L6 去重）
}
if ( event_code == LV_EVENT_VALUE_CHANGED &&  !lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      USBC32POFF( e );
      setSwitch("typeC32", false);
}
}

void ui_event_USBC1Switch( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED &&  lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      USBC1PON( e );
      setSwitch("typeC1", true);
}
if ( event_code == LV_EVENT_VALUE_CHANGED &&  !lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      USBC1POFF( e );
      setSwitch("typeC1", false);
}
}

void ui_event_USBASwitch( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED &&  lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      USBA45ON( e );
      setSwitch("usbA", true);
}
if ( event_code == LV_EVENT_VALUE_CHANGED &&  !lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      USBA45OFF( e );
      setSwitch("usbA", false);
}
}

void ui_event_Weather( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_WeatherScreen, LV_SCR_LOAD_ANIM_FADE_ON, 100, 0, &ui_WeatherScreen_screen_init);
      lvgl_group_to_weather();
}
}

void ui_event_Setting( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_SettingScreen, LV_SCR_LOAD_ANIM_FADE_ON, 200, 0, &ui_SettingScreen_screen_init);
      lvgl_group_to_setting();
}
}

void ui_event_WiFiWebPage(lv_event_t * e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_RELEASED) {
        _ui_screen_change(&ui_WiFiScreen, LV_SCR_LOAD_ANIM_NONE, 0, 0, &ui_WiFiScreen_screen_init);
        lvgl_group_to_wifi();
    }
}

void ui_event_AdvancedSetting( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_AdvancedSettingScreen, LV_SCR_LOAD_ANIM_FADE_ON, 100, 0, &ui_AdvancedSettingScreen_screen_init);
      lvgl_group_to_advancedsetting();
}
}

void ui_event_FanSwitch( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED &&  lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      FanSwitchON( e );
      setSwitch("fan", true);
}
if ( event_code == LV_EVENT_VALUE_CHANGED &&  !lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      FanSwitchOFF( e );
      setSwitch("fan", false);
}
}

void ui_event_RotationPlus(lv_event_t * e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_RELEASED) {
        RotationPlus(e);
        // 增加旋转角度，范围0-3循环（TFT_eSPI/LVGL 仅支持 4 个方向，
        // 原 %5 的第 5 态与 0° 相同并被持久化，每轮多一次无变化步进，审查 L3）
        rotation = (rotation + 1) % 4;
        display_set_rotation(rotation);
    }
}

void ui_event_RotationMinus(lv_event_t * e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_RELEASED) {
        RotationMinus(e);
        // 减少旋转角度，范围0-3循环
        rotation = (rotation == 0) ? 3 : (rotation - 1);
        display_set_rotation(rotation);
    }
}

void ui_event_SliderBrightness( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED) {
      _ui_slider_set_text_value( ui_Brightness, target, "", "%");
      int slider_value = lv_slider_get_value(target);
      brightness = (uint8_t)(slider_value * 2.55f + 0.5f); // 加0.5是为了四舍五入
      backlight_set(brightness);
}
}

void ui_event_Back( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_MainScreen, LV_SCR_LOAD_ANIM_FADE_ON, 200, 0, &ui_MainScreen_screen_init);
      lvgl_group_to_main();
      save_setting();
}
}

void ui_event_USBA1Adjust(lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_VALUE_CHANGED) {
        USBA1Adjust(e);
        voltage0_adc = (float)(lv_slider_get_value(ui_USBA1Adjust)) * 0.01f;
    }
}

void ui_event_USBA2Adjust( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_VALUE_CHANGED) {
      USBA2Adjust( e );
      voltage1_adc = (float)(lv_slider_get_value(ui_USBA2Adjust)) * 0.01f;
}
}

void ui_event_ThermometerAdjust( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_VALUE_CHANGED) {
      TempAdjust( e );
      temperature_adc = (float)(lv_slider_get_value(ui_ThermometerAdjust)) * 0.01f;
}
}

void ui_event_ThermometerControl( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED &&  lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      TempControlON( e );
      setSwitch("fanTemp", true);
}
if ( event_code == LV_EVENT_VALUE_CHANGED &&  !lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      TempControlOFF( e );
      setSwitch("fanTemp", false);
}
}

void ui_event_LEDControl( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED &&  lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      LEDControlON( e );
      setSwitch("chargeLed", true);
}
if ( event_code == LV_EVENT_VALUE_CHANGED &&  !lv_obj_has_state(target,LV_STATE_CHECKED)  ) {
      LEDControlOFF( e );
      setSwitch("chargeLed", false);
}
}

void ui_event_SyncTimeAdjust( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);lv_obj_t * target = lv_event_get_target(e);

if ( event_code == LV_EVENT_VALUE_CHANGED) {
    float value = lv_slider_get_value(target) / 10.0f;
    int value_full = round(value * 10);
    int value_int = value_full / 10;
    int value_frac = value_full % 10;
    lv_label_set_text_fmt(ui_TextSyncTimeAdjust, "%d.%d小时", value_int, value_frac);
    SyncTime = value;
    time_server_setsynctime(SyncTime);
}
}

void ui_event_AdvancedSettingBack( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_SettingScreen, LV_SCR_LOAD_ANIM_FADE_ON, 100, 0, &ui_SettingScreen_screen_init);
      lvgl_group_to_setting();
      save_advanced_setting();
}
}

void ui_event_WIFIStart(lv_event_t * e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_RELEASED) {
        WIFIStart(e);
        if (WiFi.status() == WL_CONNECTED) {
            // 已连接：本按钮此时文本为"更新天气时间"，仅请求刷新天气/时间，不进入配网
            weather_request_refresh();
        } else {
            // 未连接：本按钮文本为"启动无线配网"，进入配网门户
            wificonfig_flag = true;
        }
    }
}

void ui_event_WIFIReset(lv_event_t * e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_RELEASED) {
        WIFIResrt(e);
        wifireset();
    }
}

void ui_event_WIFIBack(lv_event_t * e)
{
    lv_event_code_t event_code = lv_event_get_code(e);

    if(event_code == LV_EVENT_RELEASED) {
        _ui_screen_change(&ui_SettingScreen, LV_SCR_LOAD_ANIM_FADE_ON, 200, 0, &ui_SettingScreen_screen_init);
        lvgl_group_to_setting();
    }
}

void ui_event_WeatherBack( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_MainScreen, LV_SCR_LOAD_ANIM_FADE_ON, 100, 0, &ui_MainScreen_screen_init);
      lvgl_group_to_main();
}
}

void ui_event_WeatherSetting( lv_event_t * e) {
    lv_event_code_t event_code = lv_event_get_code(e);

if ( event_code == LV_EVENT_RELEASED) {
      _ui_screen_change( &ui_SettingScreen, LV_SCR_LOAD_ANIM_FADE_ON, 100, 0, &ui_SettingScreen_screen_init);
      lvgl_group_to_setting();
}
}
