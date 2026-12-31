#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "aht20.h"
#include "mpu6050.h"
#include "flash_storage.h"

/* 共享变量在 app_data.c 中定义。读取传感器数据前，先检查对应的有效标志。 */
extern AHT20_Data g_aht20_data;
extern bool g_aht20_valid;
extern MPU6050_Data g_mpu6050_data;
extern bool g_mpu6050_valid;

/* 中断更新计数，主循环读取。声明和定义都需要保留 volatile。 */
extern volatile uint32_t g_tim1_ticks;  // 200 ms，LED 闪烁计时
extern volatile uint32_t g_tim2_ticks;  // 5 ms，读取 MPU6050
extern volatile uint32_t g_tim3_ticks;  // 2000 ms，启动 AHT20 测量
extern volatile uint32_t g_tim4_ticks;  // 200 ms，更新 OLED 画面

extern CarState g_car_state;
extern bool g_collision_alarm;

// OLED 页面类型
typedef enum
{
    PAGE_MAIN = 0,             // 主页面
    PAGE_AHT20_SETTINGS,       // 温湿度设置页面
    PAGE_AHT20_Record,         // 温湿度数据页面
    PAGE_CLASH_Record,         // MPU6050 数据页面
    PAGE_CLASH,                // 碰撞数据页面
    PAGE_MPU6050_DATA          // MPU6050 数据页面
} Page;

// 当前显示的页面
extern Page g_page;

// 当前使用的温湿度报警阈值
extern Settings g_settings;

extern Settings edit_settings;

typedef enum
{
    SET_TEMP_WARNING = 0,  // 一级温度
    SET_TEMP_ALARM,        // 二级温度
    SET_HUM_HIGH,          // 湿度上限
    SET_HUM_LOW,           // 湿度下限
    SET_COUNT              // 设置项总数
} SettingItem;

extern SettingItem g_setting_item;
