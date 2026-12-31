#pragma once
#include "main.h"
#include <stdbool.h>

/* 以十分之一为单位保存数据，例如 253 表示 25.3 ℃，避免浮点格式化。 */
typedef struct {
    int16_t temperature_x10;
    uint16_t humidity_x10;
} AHT20_Data;

/* 仅在初始化阶段有延时。所有 I2C 操作放在主循环，定时中断只置标志。 */
DriverStatus AHT20_Init(void);
/* 建议每 2 s 触发一次。上一轮尚未完成时返回 DRV_BUSY。 */
DriverStatus AHT20_Start(void);
/* true 表示本轮测量尚未结束，应继续调用 AHT20_Read()。此查询不访问 I2C。 */
bool AHT20_IsMeasuring(void);
/* 触发后在主循环轮询。DRV_BUSY 表示仍在转换，DRV_OK 时才更新 data。
 * DRV_TIMEOUT 或 DRV_ERROR 时丢弃本次结果，下一周期可重新 Start。 */
DriverStatus AHT20_Read(AHT20_Data *data);
