#include "alarm.h"
#include "app_data.h"
#include "led.h"
#include "buzzer.h"

// 温湿度回差，传感器数据单位为0.1℃和0.1%RH
#define TEMP_HYSTERESIS    20    // 温度回差2℃
#define HUM_HYSTERESIS     20    // 湿度回差2%RH


/**
 * @brief 判断当前系统的报警状态
 *
 * 优先级从高到低依次为
 * 疑似碰撞、二级温度报警、一级预警、
 * 传感器故障、正常运行。
 *
 * @return 当前报警状态
 */
static AlarmState Alarm_GetState(void)
{
    // static变量能够保留上一次调用时的状态
    // 用于实现温湿度回差，避免LED在阈值附近频繁切换
    static bool temp_warning = false;
    static bool temp_alarm = false;
    static bool hum_warning = false;

    // 保存上一次使用的阈值
    static Settings last_settings = {0};

    // ==================== 碰撞报警 ====================

    // 碰撞报警优先级最高
    // 即使温湿度传感器故障，也必须能够正常报警
    if (g_collision_alarm)
    {
        return ALARM_COLLISION;
    }

    // ==================== 温湿度数据检查 ====================

    // AHT20数据无效时，不使用上一次的旧数据进行判断
    if (!g_aht20_valid)
    {
        return ALARM_FAULT;
    }

    // 获取当前温湿度
    int temp = g_aht20_data.temperature_x10;
    int hum  = g_aht20_data.humidity_x10;

    // 将设置的阈值转换为与传感器相同的单位
    int temp_low  = g_settings.temp_warning * 10;
    int temp_high = g_settings.temp_alarm * 10;
    int hum_high  = g_settings.hum_high * 10;
    int hum_low   = g_settings.hum_low * 10;

    // 如果用户修改了报警阈值，清除之前的报警状态
    // 使用新的阈值重新进行判断
    if (last_settings.temp_warning != g_settings.temp_warning ||
        last_settings.temp_alarm   != g_settings.temp_alarm   ||
        last_settings.hum_high     != g_settings.hum_high     ||
        last_settings.hum_low      != g_settings.hum_low)
    {
        temp_warning = false;
        temp_alarm = false;
        hum_warning = false;

        last_settings = g_settings;
    }

    // ==================== 一级温度预警 ====================

    // 例如一级阈值为35℃
    // 温度达到35℃时进入预警状态
    // 温度降低到33℃时解除预警
    if (temp >= temp_low)
    {
        temp_warning = true;
    }
    else if (temp <= temp_low - TEMP_HYSTERESIS)
    {
        temp_warning = false;
    }

    // ==================== 二级温度报警 ====================

    // 例如二级阈值为45℃
    // 温度达到45℃时进入报警状态
    // 温度降低到43℃时解除二级报警
    if (temp >= temp_high)
    {
        temp_alarm = true;
    }
    else if (temp <= temp_high - TEMP_HYSTERESIS)
    {
        temp_alarm = false;
    }

    // ==================== 湿度异常判断 ====================

    // 湿度超过上限或者低于下限
    if (hum > hum_high || hum < hum_low)
    {
        hum_warning = true;
    }
    // 两端各留 2%RH 回差。例如设置为 50%～55%，恢复到 52%～53% 时解除预警。
    else if (hum <= hum_high - HUM_HYSTERESIS &&
             hum >= hum_low + HUM_HYSTERESIS)
    {
        hum_warning = false;
    }

    // ==================== 判断最终报警状态 ====================

    // 二级温度报警
    if (temp_alarm)
    {
        return ALARM_DANGER;
    }

    // 一级温度预警或者湿度异常
    if (temp_warning || hum_warning)
    {
        return ALARM_WARNING;
    }

    // MPU6050数据无效或者正在进行静止校准
    if (!g_mpu6050_valid ||
        g_car_state == CAR_NO_DATA ||
        g_car_state == CAR_CALIBRATING)
    {
        return ALARM_FAULT;
    }

    // 所有检测均正常
    return ALARM_NORMAL;
}


/**
 * @brief 根据报警状态控制LED和蜂鸣器
 *
 * TIM1每200ms产生一次中断，g_tim1_ticks自增一次。
 * 通过判断计数值的变化实现灯光闪烁。
 *
 * 本函数不使用Delay_ms()，不会主动阻塞主循环。
 */
void Alarm_Update(void)
{
    // 上一次的报警状态
    static AlarmState last_state = ALARM_NORMAL;

    // 上一次处理的TIM1计数值
    static uint32_t last_tick = 0;

    // 进入当前报警状态时的TIM1计数值
    static uint32_t start_tick = 0;

    // 标记是否为第一次调用
    static bool first_run = true;

    // 获取当前报警状态和TIM1计数值
    AlarmState state = Alarm_GetState();
    uint32_t now = g_tim1_ticks;

    // ==================== 判断是否需要更新 ====================

    // 第一次运行或者报警状态发生变化时，立即更新
    if (first_run || state != last_state)
    {
        first_run = false;
        last_state = state;

        // 重新开始计算闪烁时间
        start_tick = now;
    }
    // 报警状态没有变化，TIM1也没有产生新的中断
    // 保持当前灯光和蜂鸣器状态
    else if (now == last_tick)
    {
        return;
    }

    // 保存本次处理的计数值
    last_tick = now;

    // 计算进入当前状态后，TIM1产生了多少次中断
    uint32_t ticks = now - start_tick;

    // ==================== 控制LED和蜂鸣器 ====================

    switch (state)
    {
        // 正常运行，绿灯常亮
        case ALARM_NORMAL:

            LED_Set(LED_GREEN);
            Buzzer_Off();

            break;

        // 一级温度预警或者湿度异常，蓝灯常亮
        case ALARM_WARNING:

            LED_Set(LED_BLUE);
            Buzzer_Off();

            break;

        // 二级温度报警，红灯常亮
        case ALARM_DANGER:

            LED_Set(LED_RED);
            Buzzer_Off();

            break;

        // 疑似碰撞，红蓝灯交替闪烁，蜂鸣器间歇鸣叫
        case ALARM_COLLISION:

            // 偶数次，红灯亮，蜂鸣器响
            if (ticks % 2 == 0)
            {
                LED_Set(LED_RED);
                Buzzer_On();
            }
            // 奇数次，蓝灯亮，蜂鸣器关闭
            else
            {
                LED_Set(LED_BLUE);
                Buzzer_Off();
            }

            break;

        // 传感器故障，蓝灯慢闪
        case ALARM_FAULT:

            // TIM1每200ms中断一次
            // 5次中断为1000ms
            // 每1000ms切换一次蓝灯状态
            if ((ticks / 5) % 2 == 0)
            {
                LED_Set(LED_BLUE);
            }
            else
            {
                LED_Set(0);
            }

            Buzzer_Off();

            break;

        // 异常情况下关闭所有输出
        default:

            LED_Set(0);
            Buzzer_Off();

            break;
    }
}
