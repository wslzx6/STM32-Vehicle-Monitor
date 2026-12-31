#pragma once
#include "main.h"

// 与串口协议和历史记录一致，Year 取 0～99，对应 2000～2099 年。
typedef struct { uint8_t Year, Month, Date; } ClockDate;
typedef struct { uint8_t Hours, Minutes, Seconds; } ClockTime;

bool RTC_ClockInit(void);
bool RTC_SetClock(const ClockDate *date, const ClockTime *time);
bool RTC_ReadClock(ClockDate *date, ClockTime *time);  // 只读时分秒可传入空日期指针
