#include "rtc.h"

#define DAY_SECONDS 86400UL
static bool ready;

// F103 的 RTC 只有秒计数器。以 2000/01/01 为起点，日期和时间来自同一个计数值。
// 2000～2099 之间每四年一个闰年，世纪年 2000 也是闰年。
static unsigned MonthDays(unsigned year, unsigned month)
{
    static const uint8_t days[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (month == 2 && year % 4 == 0) return 29;
    return days[month];
}

static unsigned YearDays(unsigned year)
{
    return year % 4 == 0 ? 366U : 365U;
}

// 晶振缺失时不让串口、传感器和报警一起卡住。
static bool WaitFlag(uint16_t flag)
{
    uint32_t start = Tick_Millis();
    while (RTC_GetFlagStatus(flag) == RESET) {
        if (Tick_Millis() - start >= 100U) return false;
    }
    return true;
}

bool RTC_ClockInit(void)
{
    ready = false;
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
    PWR_BackupAccessCmd(ENABLE);
    // 仅在原先使用其他时钟源时复位备份域，切换到板上的 32.768 kHz 晶振。
    uint32_t source = RCC->BDCR & RCC_BDCR_RTCSEL;
    if (source && source != RCC_RTCCLKSource_LSE) BKP_DeInit();
    RCC_LSEConfig(RCC_LSE_ON);
    uint32_t start = Tick_Millis();
    while (RCC_GetFlagStatus(RCC_FLAG_LSERDY) == RESET) {
        if (Tick_Millis() - start >= 5000U) return false;
    }
    RCC_RTCCLKConfig(RCC_RTCCLKSource_LSE);
    RCC_RTCCLKCmd(ENABLE);
    RTC_ClearFlag(RTC_FLAG_RSF);
    if (!WaitFlag(RTC_FLAG_RSF) || !WaitFlag(RTC_FLAG_RTOFF)) return false;
    RTC_SetPrescaler(32767U);
    if (!WaitFlag(RTC_FLAG_RTOFF)) return false;
    // 上电后串口校时标记仍为 false，校时前不把旧时间当作有效数据。
    ready = true;
    return true;
}

bool RTC_SetClock(const ClockDate *date, const ClockTime *time)
{
    if (!ready || !date || !time || date->Year > 99 || date->Month < 1 ||
        date->Month > 12 || date->Date < 1 || date->Date > MonthDays(date->Year, date->Month) ||
        time->Hours > 23 || time->Minutes > 59 || time->Seconds > 59) return false;

    uint32_t days = date->Date - 1U;
    for (unsigned y = 0; y < date->Year; ++y) days += YearDays(y);
    for (unsigned m = 1; m < date->Month; ++m) days += MonthDays(date->Year, m);
    uint32_t seconds = days * DAY_SECONDS + time->Hours * 3600U + time->Minutes * 60U + time->Seconds;

    if (!WaitFlag(RTC_FLAG_RTOFF)) return false;
    RTC_SetCounter(seconds);
    return WaitFlag(RTC_FLAG_RTOFF);
}

bool RTC_ReadClock(ClockDate *date, ClockTime *time)
{
    if (!ready || !time || RCC_GetFlagStatus(RCC_FLAG_LSERDY) == RESET) return false;
    // 两个 16 位寄存器组成一个计数值。读取恰逢低位进位时，再读一次。
    uint32_t seconds = RTC_GetCounter();
    uint32_t again = RTC_GetCounter();
    if (seconds != again) seconds = RTC_GetCounter();

    uint32_t days = seconds / DAY_SECONDS;
    if (days >= 36525U) return false;   // 超出串口支持的年份
    time->Hours = (uint8_t)((seconds / 3600U) % 24U);
    time->Minutes = (uint8_t)((seconds / 60U) % 60U);
    time->Seconds = (uint8_t)(seconds % 60U);
    if (date) {
        unsigned year = 0, month = 1;
        while (days >= YearDays(year)) {
            days -= YearDays(year);
            ++year;
        }
        while (days >= MonthDays(year, month)) {
            days -= MonthDays(year, month);
            ++month;
        }
        date->Year = (uint8_t)year;
        date->Month = (uint8_t)month;
        date->Date = (uint8_t)(days + 1U);
    }
    return true;
}
