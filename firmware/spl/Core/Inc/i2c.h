#pragma once
#include "main.h"

// 地址统一用 7 位表示。timeout 是整次传输的超时时间，单位 ms。
// 所有设备共用硬件 I2C1，只从主循环调用，寄存器地址均为一个字节。
void Bus_Init(void);
DriverStatus Bus_Probe(uint8_t addr, unsigned attempts, uint32_t timeout);
DriverStatus Bus_Write(uint8_t addr, const uint8_t *data, uint16_t len, uint32_t timeout);
DriverStatus Bus_Read(uint8_t addr, uint8_t *data, uint16_t len, uint32_t timeout);
DriverStatus Bus_WriteReg(uint8_t addr, uint8_t reg, const uint8_t *data, uint16_t len, uint32_t timeout);
DriverStatus Bus_ReadReg(uint8_t addr, uint8_t reg, uint8_t *data, uint16_t len, uint32_t timeout);
