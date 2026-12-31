#include "i2c.h"

// PB6 为 SCL，PB7 为 SDA。外部模块或载板提供上拉电阻。
void Bus_Init(void)
{
    GPIO_InitTypeDef gpio;
    I2C_InitTypeDef config;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);
    gpio.GPIO_Pin = GPIO_Pin_6 | GPIO_Pin_7;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode = GPIO_Mode_AF_OD;
    GPIO_Init(GPIOB, &gpio);

    I2C_DeInit(I2C1);
    I2C_StructInit(&config);
    config.I2C_ClockSpeed = 400000U;
    config.I2C_DutyCycle = I2C_DutyCycle_2;
    config.I2C_Ack = I2C_Ack_Enable;
    config.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init(I2C1, &config);
    I2C_Cmd(I2C1, ENABLE);
}

// 只读 SR1，避免过早清除 ADDR。每次事务都带超时，模块拔掉时能返回主循环。
static DriverStatus WaitEvent(uint16_t mask, uint32_t start, uint32_t timeout)
{
    for (;;) {
        uint16_t sr = I2C1->SR1;
        if (sr & (I2C_SR1_AF | I2C_SR1_ARLO | I2C_SR1_BERR | I2C_SR1_OVR)) return DRV_ERROR;
        if (sr & mask) return DRV_OK;
        if (Tick_Millis() - start >= timeout) return DRV_TIMEOUT;
    }
}

static void ClearAddress(void)
{
    // F1 要求按顺序读取这两个寄存器，随后外设才会释放 SCL。
    (void)I2C1->SR1;
    (void)I2C1->SR2;
}

static DriverStatus SendAddress(uint8_t addr, uint8_t direction, uint32_t start, uint32_t timeout)
{
    I2C_GenerateSTART(I2C1, ENABLE);
    DriverStatus status = WaitEvent(I2C_SR1_SB, start, timeout);
    if (status != DRV_OK) return status;
    I2C_Send7bitAddress(I2C1, (uint8_t)(addr << 1), direction);
    return WaitEvent(I2C_SR1_ADDR, start, timeout);
}

// 单字节、双字节和连续接收的 ACK、STOP 时序不同。
// 短临界区只保护相邻寄存器操作，不在关闭中断时等待外设。
static DriverStatus Receive(uint8_t *data, uint16_t len, uint32_t start, uint32_t timeout)
{
    DriverStatus status;
    uint32_t saved;
    if (len == 1) {
        I2C_AcknowledgeConfig(I2C1, DISABLE);
        saved = __get_PRIMASK();
        __disable_irq();
        ClearAddress();
        I2C_GenerateSTOP(I2C1, ENABLE);
        __set_PRIMASK(saved);
        status = WaitEvent(I2C_SR1_RXNE, start, timeout);
        if (status == DRV_OK) data[0] = I2C_ReceiveData(I2C1);
        return status;
    }

    if (len == 2) {
        // POS 使 NACK 作用在第二个字节。MPU6050 的 FIFO 长度正好是两个字节。
        I2C_NACKPositionConfig(I2C1, I2C_NACKPosition_Next);
        saved = __get_PRIMASK();
        __disable_irq();
        ClearAddress();
        I2C_AcknowledgeConfig(I2C1, DISABLE);
        __set_PRIMASK(saved);
    } else {
        ClearAddress();
        while (len > 3) {
            status = WaitEvent(I2C_SR1_RXNE, start, timeout);
            if (status != DRV_OK) return status;
            *data++ = I2C_ReceiveData(I2C1);
            --len;
        }
        // 还剩三个字节时，等接收寄存器和移位寄存器都有数据，才撤销 ACK。
        status = WaitEvent(I2C_SR1_BTF, start, timeout);
        if (status != DRV_OK) return status;
        I2C_AcknowledgeConfig(I2C1, DISABLE);
        *data++ = I2C_ReceiveData(I2C1);
    }

    // 最后两个字节都已收到，先发 STOP，再取走数据。
    status = WaitEvent(I2C_SR1_BTF, start, timeout);
    if (status != DRV_OK) return status;
    saved = __get_PRIMASK();
    __disable_irq();
    I2C_GenerateSTOP(I2C1, ENABLE);
    data[0] = I2C_ReceiveData(I2C1);
    data[1] = I2C_ReceiveData(I2C1);
    __set_PRIMASK(saved);
    return DRV_OK;
}

// reg = -1 表示没有寄存器地址。读寄存器时先写地址，随后发重复起始信号。
static DriverStatus Transfer(uint8_t addr, int reg, const uint8_t *tx, uint8_t *rx,
                             uint16_t len, uint32_t timeout)
{
    uint32_t start = Tick_Millis();
    DriverStatus status = DRV_OK;
    if (addr > 0x7F || (len && !tx && !rx) || (rx && !len)) return DRV_ERROR;

    while (I2C_GetFlagStatus(I2C1, I2C_FLAG_BUSY) == SET || (I2C1->CR1 & I2C_CR1_STOP)) {
        if (Tick_Millis() - start >= timeout) {
            Bus_Init();
            return DRV_TIMEOUT;
        }
    }
    I2C_NACKPositionConfig(I2C1, I2C_NACKPosition_Current);
    I2C_AcknowledgeConfig(I2C1, ENABLE);

    if (!rx || reg >= 0) {
        status = SendAddress(addr, I2C_Direction_Transmitter, start, timeout);
        if (status != DRV_OK) goto failed;
        ClearAddress();
        if (reg >= 0) I2C_SendData(I2C1, (uint8_t)reg);
        if (tx) {
            for (unsigned i = 0; i < len; ++i) {
                status = WaitEvent(I2C_SR1_TXE, start, timeout);
                if (status != DRV_OK) goto failed;
                I2C_SendData(I2C1, tx[i]);
            }
        }
        // 探测设备只发地址，没有数据要等待。
        if (reg >= 0 || len) {
            status = WaitEvent(I2C_SR1_BTF, start, timeout);
            if (status != DRV_OK) goto failed;
        }
    }

    if (rx) {
        status = SendAddress(addr, I2C_Direction_Receiver, start, timeout);
        if (status != DRV_OK) goto failed;
        status = Receive(rx, len, start, timeout);
        if (status != DRV_OK) goto failed;
    } else {
        I2C_GenerateSTOP(I2C1, ENABLE);
    }
    return DRV_OK;

failed:
    // 探测未连接的地址时 NACK 是正常情况。总线错误和超时则恢复外设配置。
    if (I2C1->SR2 & I2C_SR2_MSL) I2C_GenerateSTOP(I2C1, ENABLE);
    if (I2C1->SR1 & I2C_SR1_AF) I2C_ClearFlag(I2C1, I2C_FLAG_AF);
    else Bus_Init();
    return status;
}

DriverStatus Bus_Probe(uint8_t addr, unsigned attempts, uint32_t timeout)
{
    DriverStatus status = DRV_ERROR;
    while (attempts--) {
        status = Transfer(addr, -1, NULL, NULL, 0, timeout);
        if (status == DRV_OK) break;
    }
    return status;
}

DriverStatus Bus_Write(uint8_t addr, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (!data || !len) return DRV_ERROR;
    return Transfer(addr, -1, data, NULL, len, timeout);
}

DriverStatus Bus_Read(uint8_t addr, uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (!data || !len) return DRV_ERROR;
    return Transfer(addr, -1, NULL, data, len, timeout);
}

DriverStatus Bus_WriteReg(uint8_t addr, uint8_t reg, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (!data || !len) return DRV_ERROR;
    return Transfer(addr, reg, data, NULL, len, timeout);
}

DriverStatus Bus_ReadReg(uint8_t addr, uint8_t reg, uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (!data || !len) return DRV_ERROR;
    return Transfer(addr, reg, NULL, data, len, timeout);
}
