/* 共享变量只在这里定义一次。其他模块包含 app_data.h 即可使用。 */
#include "app_data.h"
#include "flash_storage.h"

/* 传感器数据只在主循环及其调用的函数之间共享，中断不直接读写结构体。
 * 采集成功时先更新数据，再将对应标志置为 true。
 * 通信出错时保留上一次读数并将标志置为 false，便于显示模块识别失效数据。
 */
AHT20_Data g_aht20_data = {0};       // 温度和相对湿度，单位分别为 0.1 ℃ 和 0.1 %RH
MPU6050_Data g_mpu6050_data = {0};   // 最新一组 XYZ 加速度（mg）和角速度原始值
bool g_aht20_valid = false;
bool g_mpu6050_valid = false;

/* 定时器更新次数，初值为 0。接入中断后，每个计数只由对应定时器中断加 1。
 * 主循环保存各自上次处理的计数，与当前值比较，无需清零共享变量。
 * 用无符号减法计算相差的次数，可处理计数从 UINT32_MAX 回到 0 的情况。
 */
volatile uint32_t g_tim1_ticks = 0;  // TIM1，每 200 ms 为 LED 闪烁计时
volatile uint32_t g_tim2_ticks = 0;   // TIM2，每 5 ms 通知读取 MPU6050
volatile uint32_t g_tim3_ticks = 0;   // TIM3，每 2000 ms 通知启动 AHT20 测量
volatile uint32_t g_tim4_ticks = 0;   // TIM4，每 200 ms 通知更新 OLED 画面

CarState g_car_state = CAR_NO_DATA;
bool g_collision_alarm = false;

// 上电默认显示主页面
Page g_page = PAGE_MAIN;

// 温湿度报警阈值
Settings g_settings;

// 温湿度临时拷贝，修改后再保存
Settings edit_settings;

// 当前正在编辑的温湿度报警阈值项
SettingItem g_setting_item = SET_TEMP_WARNING;
