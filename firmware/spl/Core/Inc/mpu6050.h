#pragma once
#include "main.h"
#include <stdbool.h>

typedef struct {
    int16_t accel_mg[3];   // X、Y、Z，包含重力。1000 mg = 1 g
    int16_t gyro_raw[3];   // X、Y、Z，除以 131.0 得到 °/s
} MPU6050_Data;

#define MPU6050_BATCH_MAX 8u

/* 先执行 Bus_Init。自动探测 0x68 / 0x69，配置 200 Hz、±8 g、±250 °/s。 */
DriverStatus MPU6050_Init(void);
/* 主循环收到 TIM2 的采样通知后调用。按时间先后取出最多 capacity 个样本。
 * capacity 为数组元素数，范围 1～8。成功返回实际数量，0 表示还没有完整样本。
 * -1 表示参数或通信错误，-2 表示 FIFO 溢出。负值时本批无效。 */
int MPU6050_Read(MPU6050_Data *samples, uint8_t capacity);

// 安装约定：板面水平，X 轴正向朝车头。CAR_BRAKE 表示检测到纵向减速。
typedef enum {
    CAR_NO_DATA,
    CAR_CALIBRATING,
    CAR_STEADY,
    CAR_SPEED_UP,
    CAR_BRAKE
} CarState;

/* 每取得一组新样本，将其赋给 g_mpu6050_data，并将 g_mpu6050_valid 置为 true。
 * 然后依次调用以下两个函数各一次。count == 0 时不要重复处理旧样本。
 * 上电保持静止约 1 秒。校准完成前返回 CAR_CALIBRATING，不判定碰撞。 */
CarState CarState_Update(void);

/* 一次连续超限仅在第二个样本返回 true。由上层保存报警，直至用户确认。
 * 这里仅判定疑似冲击，不控制蜂鸣器、指示灯或 Flash。 */
bool Collision_Detect(void);
