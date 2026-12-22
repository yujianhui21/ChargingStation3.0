#include "weather.h"

Weather::Weather()
{

}

void Weather::SetApi(String apiKey)
{
    this->apiKey = apiKey;
}

void Weather::SetLocation(String location)
{
    this->location = location;
}

void Weather::SetApiHost(String apiHost)
{
    this->apiHost = apiHost;
}

// 天气响应体上限（字节）：防异常 Content-Length 造成无界分配
#define WEATHER_MAX_BYTES 4096

bool Weather::updateWeather()
{
    HTTPClient http;   //用于访问网络
    http.begin("https://" + this->apiHost + "/v7/weather/now?location=" + this->location + "&key=" + this->apiKey); //获取天气信息
    int httpcode = http.GET();   //发送GET请求
    // 非 200（Key/Host 配错等）：直接结束，绝不触碰未初始化的 stream/size
    if (httpcode != HTTP_CODE_OK)
    {
        http.end();
        return false;
    }

    // 必须在 http.end() 之前读完响应体：end() 会关闭连接并置空内部 client，
    // 之后再 getStreamPtr()/readBytes() 即解引用已释放对象（原崩溃根因）
    int size = http.getSize();
    WiFiClient *stream = http.getStreamPtr();
    uint8_t *inbuff = nullptr;
    size_t in_size = 0;
    if (stream != nullptr && size > 0 && size <= WEATHER_MAX_BYTES)
    {
        inbuff = (uint8_t *)malloc(size + 1);
        if (inbuff != nullptr)
        {
            in_size = stream->readBytes(inbuff, size);
        }
    }
    else if (stream != nullptr && size < 0)
    {
        // 分块传输（无 Content-Length）：按已到达数据增量读取，总量设上限
        inbuff = (uint8_t *)malloc(WEATHER_MAX_BYTES + 1);
        if (inbuff != nullptr)
        {
            unsigned long lastData = millis();
            while (in_size < WEATHER_MAX_BYTES
                   && (stream->available() > 0 || stream->connected())
                   && millis() - lastData < 3000)
            {
                size_t avail = stream->available();
                if (avail == 0)
                {
                    delay(10);
                    continue;
                }
                if (avail > WEATHER_MAX_BYTES - in_size) avail = WEATHER_MAX_BYTES - in_size;
                size_t n = stream->readBytes(inbuff + in_size, avail);
                if (n == 0) break;
                in_size += n;
                lastData = millis();
            }
        }
    }
    // 明文 JSON 走以 '\0' 结尾的解析重载，必须在释放前补齐终止符
    // （gzip 分支使用带长度的 deserializeJson，不受影响）
    if (inbuff != nullptr) inbuff[in_size] = '\0';
    http.end();   //读完之后再结束连接

    bool ok = false;
    if (inbuff != nullptr && in_size >= 4)
    {
        bool is_gzip = (inbuff[0] == 0x1f && inbuff[1] == 0x8b);
        if (is_gzip)
        {
            uint8_t *outbuf = nullptr;
            uint32_t out_size = 0;
            int32_t result = ArduinoUZlib::decompress(inbuff, (uint32_t)in_size, outbuf, out_size);
            if (result > 0 && outbuf != nullptr)
            {
                DeserializationError e = deserializeJson(doc, (const char *)outbuf, out_size);
                if (!e && doc["now"].is<JsonObject>())
                {
                    now = doc["now"].as<JsonObject>();
                    ok = true;
                }
                free(outbuf);   //解压输出必须释放（原实现每次成功都泄漏一整块）
            }
        }
        else
        {
            // 非 gzip 的明文 JSON（代理/网络剥离 Content-Encoding 时）：直接解析
            DeserializationError e = deserializeJson(doc, (const char *)inbuff);
            if (!e && doc["now"].is<JsonObject>())
            {
                now = doc["now"].as<JsonObject>();
                ok = true;
            }
        }
    }
    if (inbuff != nullptr) free(inbuff);
    return ok;   //解析失败返回 false，由调用方决定重试/保留旧数据（原实现恒 true）
}

int Weather::getTemp()
{
    return now["temp"].as<int>();
}

int Weather::getWeather()
{
    return now["icon"].as<int>();
}

String Weather::getWeatherText()
{
    return now["text"].as<String>();
}

int Weather::getHumidity()
{
    return now["humidity"].as<int>();
}
