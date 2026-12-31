#pragma once

#include <stdbool.h>
#include <stdint.h>

// 湿度上下限至少相差 5 个百分点，两端各留 2 个百分点的回差。
#define HUM_MIN_GAP 5

/* 只在主循环调用。上电先调用一次 Flash_Init()，不要在定时器或按键中断里擦写。
 * 阈值用整数 ℃ 和 %RH。与 AHT20 的十倍读数比较时，记得把阈值乘 10。 */
typedef struct {
    uint16_t temp_warning;  // 一级温度，默认 35 ℃
    uint16_t temp_alarm;    // 二级温度，默认 45 ℃
    uint16_t hum_high;      // 湿度上限，默认 80 %RH
    uint16_t hum_low;       // 湿度下限，默认 30 %RH
} Settings;

typedef enum {
    RECORD_TEMP = 0,       // 超温
    RECORD_COLLISION       // 疑似碰撞
} RecordType;

// 每类独立保留 4 条，正好对应 OLED 的 4 行。索引 0 始终是最新一条。
#define FLASH_RECORD_LIMIT 4U

typedef struct {
    uint8_t year, month, day;       // 例如 2026/12/24 填 26、12、24
    uint8_t hour, minute, second;   // 24 小时制
    uint8_t type;                   // 填 RECORD_TEMP 或 RECORD_COLLISION
    uint8_t time_valid;             // 已校时填 1，未校时填 0，此时忽略并清零日期时间
    int16_t value;                  // 超温用 0.1 ℃（385 表示 38.5 ℃），碰撞峰值用 mg
} HistoryRecord;

// 仅扫描和恢复数据，首次上电或找不到有效内容时不会自动擦写。
void Flash_Init(void);

// 返回 true 表示已从 Flash 恢复。无有效设置时返回 false，并给非空 out 填入默认值。
bool Flash_LoadSettings(Settings *out);

// 用户确认修改后调用。参数非法、未初始化或写入失败返回 false。相同设置不重复写入。
bool Flash_SaveSettings(const Settings *settings);

// 每次事件只调用一次。满 4 条时自动移除同类最早的记录。失败时返回 false。
bool Flash_SaveRecord(const HistoryRecord *record);
uint8_t Flash_GetRecordCount(RecordType type);
bool Flash_ReadRecord(RecordType type, uint8_t index, HistoryRecord *out);

// 仅清除指定类型的历史，保留另一类历史和设置。清空结果也会断电保存。
bool Flash_ClearRecord(RecordType type);
