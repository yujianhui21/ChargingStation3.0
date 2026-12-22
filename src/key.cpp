#include <key.h>

static lv_indev_t* keypad_indev = NULL;
// 添加一个变量跟踪slider是否被选中
static bool slider_selected = false;
static const uint32_t KEY_STABLE_MS = 20;   // 三键去抖稳定窗

// 按键读取回调函数
static void keypad_read(lv_indev_drv_t* drv, lv_indev_data_t* data)
{
    static uint32_t last_key = 0;

    // 三键统一消抖：维护一个只在原始状态连续稳定 ≥20ms 后才提交的 debounced_state。
    // 不稳定窗口内保持上一次已提交状态（不再像上一版那样直接上报 RELEASED，
    // 否则按压中抖动仍会产生 虚假释放→再按 的双事件）。
    static uint8_t raw_state = 0;        // bit0=LEFT bit1=ENTER bit2=RIGHT
    static uint8_t debounced_state = 0;  // 已确认稳定的按键状态
    static uint32_t raw_change_time = 0; // 最近一次原始状态变化时刻
    static bool enter_handled = false;   // ENTER 本次按下是否已处理（按下沿触发）
    uint8_t raw = 0;
    if (!digitalRead(SWITCH_LEFT))  raw |= 1;
    if (!digitalRead(SWITCH_ENTER)) raw |= 2;
    if (!digitalRead(SWITCH_RIGHT)) raw |= 4;
    uint32_t now_ms = millis();
    if (raw != raw_state)
    {
        raw_state = raw;
        raw_change_time = now_ms;
    }
    if (now_ms - raw_change_time >= KEY_STABLE_MS)
    {
        debounced_state = raw_state;
    }
    bool left_pressed = (debounced_state & 1) != 0;
    bool right_pressed = (debounced_state & 4) != 0;
    bool enter_pressed = (debounced_state & 2) != 0;
    
    // 获取当前聚焦的对象
    lv_obj_t* focused_obj = NULL;
    lv_group_t* group = lv_group_get_default();
    if(group) {
        focused_obj = lv_group_get_focused(group);
    }
    
    bool is_slider = focused_obj ? lv_obj_check_type(focused_obj, &lv_slider_class) : false;
    
    // 检测各按键状态
    if(left_pressed) {
        data->state = LV_INDEV_STATE_PRESSED;
        // 只有当slider被选中时才使用LEFT/RIGHT调整值
        if(is_slider && slider_selected) {
            data->key = LV_KEY_LEFT;  // 对slider使用LEFT键减小值
            last_key = LV_KEY_LEFT;
        } else {
            data->key = LV_KEY_PREV;  // 否则移动焦点
            last_key = LV_KEY_PREV;
        }
    }
    else if(right_pressed) {
        data->state = LV_INDEV_STATE_PRESSED;
        // 只有当slider被选中时才使用LEFT/RIGHT调整值
        if(is_slider && slider_selected) {
            data->key = LV_KEY_RIGHT;  // 对slider使用RIGHT键增加值
            last_key = LV_KEY_RIGHT;
        } else {
            data->key = LV_KEY_NEXT;  // 否则移动焦点
            last_key = LV_KEY_NEXT;
        }
    }
    else if(enter_pressed) {  // 确认键按下
        data->state = LV_INDEV_STATE_PRESSED;
        data->key = LV_KEY_ENTER;
        last_key = LV_KEY_ENTER;
        
        // 按下沿触发一次：按住 ENTER 时 LVGL 会持续读到 PRESSED（产生长按/重复事件），
        // 原实现在这里用 200ms 时间门限，长按会每 200ms 反复 toggle slider_selected。
        // 改为 enter_handled 锁存，释放后复位。
        if (!enter_handled) {
            enter_handled = true;
            // 当确认键被按下且当前对象是slider时，切换slider的选中状态
            if(is_slider) {
                slider_selected = !slider_selected;
                if (slider_selected) {
                    lv_obj_add_state(focused_obj, LV_STATE_EDITED);
                } else {
                    lv_obj_clear_state(focused_obj, LV_STATE_EDITED);
                }
            }
        }
    }
    else {
        enter_handled = false;
        data->state = LV_INDEV_STATE_RELEASED;
        data->key = last_key;
    }
}

// 初始化LVGL按键输入设备
void key_init()
{
    pinMode(SWITCH_LEFT, INPUT);
    pinMode(SWITCH_ENTER, INPUT);
    pinMode(SWITCH_RIGHT, INPUT);
    
    // 注册LVGL输入设备
    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    
    indev_drv.type = LV_INDEV_TYPE_KEYPAD;
    indev_drv.read_cb = keypad_read;
    
    keypad_indev = lv_indev_drv_register(&indev_drv);
}

// 获取按键输入设备指针
lv_indev_t* get_keypad_indev()
{
    return keypad_indev;
}
