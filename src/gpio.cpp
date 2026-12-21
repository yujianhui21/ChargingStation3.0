#include <gpio.h>

void gpio_init()
{
      pinMode(TYPE_C32, OUTPUT);
      pinMode(TYPE_C1, OUTPUT);
      pinMode(TYPE_A, OUTPUT);
      digitalWrite(TYPE_C32, LOW);
      digitalWrite(TYPE_C1, LOW);
      digitalWrite(TYPE_A, LOW);

      ledcSetup(1, 5000, 8);
      ledcAttachPin(FAN, 1);
      ledcWrite(1, 0); 
}

void USBA_ON()
{
    USBA_Switch = true;
    digitalWrite(TYPE_A, HIGH);
}

void USBA_OFF()
{
    USBA_Switch = false;
    digitalWrite(TYPE_A, LOW);
}

void USBC32_ON()
{
    USBC32_Switch = true;
    digitalWrite(TYPE_C32, HIGH);
}

void USBC32_OFF()
{
    USBC32_Switch = false;
    digitalWrite(TYPE_C32, LOW);
}

void USBC1_ON()
{
    USBC1_Switch = true;
    digitalWrite(TYPE_C1, HIGH);
}

void USBC1_OFF()
{
    USBC1_Switch = false;
    digitalWrite(TYPE_C1, LOW);
}

void FAN_ON()
{
    ledcWrite(1, 255);
    fan_switch = true;
}

void FAN_OFF()
{
    ledcWrite(1, 0);
    fan_switch = false;
}

void TempControl_Fan(float temperature)
{
    // 手动模式（温控关）：风扇开=全速，风扇关=停
    if (tempcontrol_fan == false)
    {
        ledcWrite(1, fan_switch ? 255 : 0);
        return;
    }
    // 温控开但风扇总开关关：停（温控依赖散热开关开启，见 UI 两个独立开关）
    if (fan_switch == false)
    {
        ledcWrite(1, 0);
        return;
    }
    // 温控开 + 风扇开 + NTC 故障：安全档全速（不信任非法温度读数，防止故障时停转失去散热）
    if (ntc_fault)
    {
        ledcWrite(1, 255);
        return;
    }
    // 温控开 + 风扇开：35~45℃ 线性调速（浮点插值，原 map() 形参为 long 会把
    // 浮点温度截断成 1℃ 阶梯）；<34℃ 停转；34~35℃ 保持上一占空比（滞回区，防临界抖动）
    if (temperature > 35.0f)
    {
        float ratio = (temperature - 35.0f) / 10.0f;
        if (ratio > 1.0f) ratio = 1.0f;
        int dutyCycle = 128 + (int)(ratio * (255 - 128));
        ledcWrite(1, dutyCycle);
    }
    else if (temperature < 34.0f)
    {
        ledcWrite(1, 0);
    }
    // else: 34.0~35.0℃ 滞回区，保持当前占空比
}