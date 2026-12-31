#pragma once

// 报警状态枚举
typedef enum
{
    ALARM_NORMAL,       // 正常运行
    ALARM_WARNING,      // 一级温度预警或湿度异常
    ALARM_DANGER,       // 二级温度报警
    ALARM_COLLISION,    // 疑似碰撞
    ALARM_FAULT         // 传感器故障或尚未就绪
} AlarmState;

// 更新LED和蜂鸣器状态，在主循环中反复调用
void Alarm_Update(void);
