#include <flash.h>
#include <nvs_flash.h>
#include <esp_partition.h>

Preferences flash;

void flash_init()
{
    get_free_space(); /* Get the free space of the flash */
    load_setting(); /* Load the setting from the flash */
}

void get_free_space()
{
    flash.begin("setting");
    free_space = flash.freeEntries();
    flash.end();
}

void save_setting()
{
    flash.begin("setting");
    flash.putUInt("brightness", brightness);
    flash.putUInt("rotation", rotation);
    flash.putBool("fan_switch", fan_switch);
    flash.end();
}

void load_setting()
{
    flash.begin("setting");
    brightness = flash.getUInt("brightness", 128);
    rotation = flash.getUInt("rotation", 0);
    fan_switch = flash.getBool("fan_switch", false);
    USBC32_Switch = flash.getBool("USBC32_Switch", false);
    USBC1_Switch = flash.getBool("USBC1_Switch", false);
    USBA_Switch = flash.getBool("USBA_Switch", false);
    voltage0_adc = flash.getFloat("voltage0_adc", 10.85f);
    voltage1_adc = flash.getFloat("voltage1_adc", 10.85f);
    temperature_adc = flash.getFloat("temperature_adc", 1.0f);
    tempcontrol_fan = flash.getBool("tempcontrol_fan", false);
    led_enabled = flash.getBool("LED_enabled", false);
    flash.end();
}

void save_USBA_setting()
{
    flash.begin("setting");
    flash.putBool("USBA_Switch", USBA_Switch);
    flash.end();
}

void save_USBC_setting()
{
    flash.begin("setting");
    flash.putBool("USBC32_Switch", USBC32_Switch);
    flash.putBool("USBC1_Switch", USBC1_Switch);
    flash.end();
}

void save_advanced_setting()
{
    flash.begin("setting");
    flash.putFloat("voltage0_adc", voltage0_adc);
    flash.putFloat("voltage1_adc", voltage1_adc);
    flash.putFloat("temperature_adc", temperature_adc);
    flash.putBool("tempcontrol_fan", tempcontrol_fan);
    flash.putFloat("SyncTime", SyncTime);
    flash.putBool("LED_enabled", led_enabled);
    flash.end();
}

void save_web_config()
{
    flash.begin("setting");
    flash.putString("CityCode", CityCode);
    flash.putString("qApiHost", qWeather_ApiHost);
    flash.putString("qWeather_Key", qWeather_Key);
    flash.putUInt("TimeZone", TimeZone);
    flash.putString("NTPServer", NTPServer);
    flash.putFloat("SyncTime", SyncTime);
    flash.end();
}

void load_web_config()
{
    flash.begin("setting");
    uint32_t CityCode_Temp = (flash.getString("CityCode", "101280101")).toInt();
    if(CityCode_Temp>=101000000 && CityCode_Temp<=102000000)
    {
        CityCode = (String)(CityCode_Temp);
    }
    else
    {
        CityCode = "101280101";
    }
    qWeather_ApiHost = flash.getString("qApiHost", "");
    qWeather_Key = flash.getString("qWeather_Key", "");
    TimeZone = flash.getUInt("TimeZone", 8);
    NTPServer = flash.getString("NTPServer", "pool.ntp.org");
    SyncTime = flash.getFloat("SyncTime", 1);
    flash.end();
}

void save_wifi_config()
{
    flash.begin("setting");
    flash.putString("sta_ssid", wifisetting.sta_ssid);
    flash.putString("sta_pwd", wifisetting.sta_pwd);
    flash.end();
}

void load_wifi_config()
{
    flash.begin("setting");
    strcpy(wifisetting.sta_ssid, flash.getString("sta_ssid", "").c_str());
    strcpy(wifisetting.sta_pwd, flash.getString("sta_pwd", "").c_str());
    flash.end();
}

void delete_wifi_config()
{
    flash.begin("setting");
    flash.remove("sta_ssid");
    flash.remove("sta_pwd");
    flash.end();
}

// ===== 出厂重置 pending 标志（/api/reset 重启前落盘，启动阶段消费）=====

void save_factory_reset_pending(bool pending)
{
    flash.begin("setting");
    flash.putBool("factory_reset_pending", pending);
    flash.end();
}

// 启动阶段调用（须在 load_setting/load_wifi_config 之前）：
// 检测到 pending 标志 → 擦除全部 NVS（setting/storage/WiFiManager/ota 所有命名空间）。
// 标志本身随擦除消失，无需手动清除；调用方擦除后继续正常加载（缺失键 → 默认值）。
// 返回 true 表示执行了擦除（调用方应置 wificonfig_flag 自动进入配网门户）。
bool factory_reset_check()
{
    flash.begin("setting");
    bool pending = flash.getBool("factory_reset_pending", false);
    flash.end();
    if (!pending)
    {
        return false;
    }
    Serial.println(F("[FACTORY] 检测到出厂重置标志，擦除全部 NVS ..."));
    nvs_flash_erase();
    // 擦除后 NVS 分区处于未初始化态（ESP-IDF 文档：erase 会先 de-init，必须重新
    // init 才能使用）。缺这一步时本启动周期内所有 Preferences 操作静默失败，
    // 配网保存的凭据/设置无法落盘，下次重启会再次要求配网（审查 H6）
    esp_err_t init_err = nvs_flash_init();
    if (init_err == ESP_ERR_NVS_NO_FREE_PAGES || init_err == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        const esp_partition_t *part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
        if (part != NULL && esp_partition_erase_range(part, 0, part->size) == ESP_OK)
        {
            init_err = nvs_flash_init();
        }
    }
    if (init_err != ESP_OK)
    {
        Serial.printf("[FACTORY] NVS 重新初始化失败: %s\n", esp_err_to_name(init_err));
    }
    Serial.println(F("[FACTORY] NVS 已擦除，所有设置回默认，即将自动进入配网门户"));
    return true;
}
