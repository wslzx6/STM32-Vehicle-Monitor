#include "aht20.h"
#include "i2c.h"

#define AHT_ADDR       (0x38u << 1)  // HAL 接收左移一位的 7 位地址
#define IO_TIMEOUT_MS  10u
#define MEASURE_MS     80u
#define BUSY_LIMIT_MS  200u
#define STATUS_BUSY    0x80u
#define CALIBRATED     0x08u

static bool measuring;
static uint32_t started;

static HAL_StatusTypeDef command(uint8_t code, uint8_t param)
{
    uint8_t bytes[] = {code, param, 0x00};
    return HAL_I2C_Master_Transmit(&hi2c1, AHT_ADDR, bytes, sizeof bytes, IO_TIMEOUT_MS);
}

HAL_StatusTypeDef AHT20_Init(void)
{
    uint8_t status;
    measuring = false;
    HAL_Delay(100);  // 上电稳定时间，只在初始化时等待
    // HAL 自动在读方向设置最低位，总线上发出 0x71。
    HAL_StatusTypeDef ret = HAL_I2C_Master_Receive(&hi2c1, AHT_ADDR, &status, 1, IO_TIMEOUT_MS);
    if (ret != HAL_OK) return ret;
    if (status & STATUS_BUSY) return HAL_BUSY;
    if (!(status & CALIBRATED)) {
        // 兼容需要 BE 08 00 初始化命令的 AHT20 模块，先检查，再按需发送。
        ret = command(0xBE, 0x08);
        if (ret != HAL_OK) return ret;
        HAL_Delay(15);
        ret = HAL_I2C_Master_Receive(&hi2c1, AHT_ADDR, &status, 1, IO_TIMEOUT_MS);
        if (ret != HAL_OK) return ret;
        if ((status & (STATUS_BUSY | CALIBRATED)) != CALIBRATED) return HAL_ERROR;
    }
    HAL_Delay(10);
    return HAL_OK;
}

HAL_StatusTypeDef AHT20_Start(void)
{
    if (measuring && HAL_GetTick() - started < BUSY_LIMIT_MS) return HAL_BUSY;
    HAL_StatusTypeDef ret = command(0xAC, 0x33);
    measuring = (ret == HAL_OK);
    if (measuring) started = HAL_GetTick();
    return ret;
}

bool AHT20_IsMeasuring(void)
{
    return measuring;
}

// 仅校验状态字和 5 个数据字节。初始值 0xFF，多项式 x^8+x^5+x^4+1。
static uint8_t crc8(const uint8_t *bytes)
{
    uint8_t crc = 0xFF;
    for (int i = 0; i < 6; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (uint8_t)((crc << 1) ^ ((crc & 0x80) ? 0x31 : 0));
    }
    return crc;
}

HAL_StatusTypeDef AHT20_Read(AHT20_Data *data)
{
    uint8_t b[7];
    if (!data || !measuring) return HAL_ERROR;
    uint32_t elapsed = HAL_GetTick() - started;
    if (elapsed < MEASURE_MS) return HAL_BUSY;  // 转换期间完全不占用 I2C

    HAL_StatusTypeDef ret = HAL_I2C_Master_Receive(&hi2c1, AHT_ADDR, b, sizeof b, IO_TIMEOUT_MS);
    if (ret == HAL_BUSY || (ret == HAL_OK && (b[0] & STATUS_BUSY))) {
        if (elapsed < BUSY_LIMIT_MS) return HAL_BUSY;
        ret = HAL_TIMEOUT;
    }
    measuring = false;
    if (ret != HAL_OK) return ret;
    if (!(b[0] & CALIBRATED) || crc8(b) != b[6]) return HAL_ERROR;

    // 两个 20 位数共用 b[3]。加 2^19 后右移 20 位完成四舍五入。
    uint32_t rh = ((uint32_t)b[1] << 12) | (b[2] << 4) | (b[3] >> 4);
    uint32_t t = ((uint32_t)(b[3] & 0x0F) << 16) | (b[4] << 8) | b[5];
    data->humidity_x10 = (uint16_t)((rh * 1000u + 524288u) >> 20);
    data->temperature_x10 = (int16_t)((int32_t)((t * 2000u + 524288u) >> 20) - 500);
    return HAL_OK;
}
