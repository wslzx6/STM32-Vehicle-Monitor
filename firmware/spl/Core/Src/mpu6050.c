#include "mpu6050.h"
#include "i2c.h"
#include "app_data.h"
#include <stdlib.h>
#include <string.h>

enum {
    SMPLRT_DIV = 0x19, CONFIG_REG = 0x1A, GYRO_CONFIG = 0x1B, ACCEL_CONFIG = 0x1C,
    FIFO_EN = 0x23, INT_STATUS = 0x3A, USER_CTRL = 0x6A, PWR_MGMT_1 = 0x6B,
    PWR_MGMT_2 = 0x6C, FIFO_COUNT_H = 0x72, FIFO_R_W = 0x74, WHO_AM_I = 0x75,
    FRAME_BYTES = 12, FIFO_BYTES = 1024
};

static uint8_t address;  // 7 位设备地址，0 表示需要初始化

// 以下为模型车台架调试初值。采样频率 200 Hz，每帧 5 ms，1000 mg = 1 g。
enum {
    FORWARD_AXIS = 0,      // 车头沿 X 轴选 0，沿 Y 轴选 1
    FORWARD_SIGN = 1,      // 轴的负方向朝车头时改为 -1
    CAL_SAMPLES = 200,     // 连续静置约 1 秒
    DRIVE_WINDOW = 32,     // 取最近 160 ms 的纵向加速度
    DRIVE_MG = 120,        // 进入加速或减速的阈值
    STEADY_MG = 60,        // 恢复平稳的阈值
    IMPACT_MG = 2200,      // 三轴动态合加速度阈值
    IMPACT_XY_MG = 1200    // 水平合加速度阈值，减少垂直颠簸误报
};

static int32_t offset[3];           // 静止时各轴的平均读数，包含重力分量
static int32_t cal_sum[3];
static unsigned cal_count;
static int16_t window[DRIVE_WINDOW];
static int32_t window_sum;
static unsigned window_index;
static CarState drive_state;
static unsigned hit_count;

// 丢帧后不能把前后的样本当成连续数据。保留已完成的校准，重新积累滤波数据。
static void reset_history(void)
{
    if (cal_count < CAL_SAMPLES) cal_count = 0;
    memset(window, 0, sizeof window);
    window_sum = 0;
    window_index = 0;
    drive_state = CAR_STEADY;
    hit_count = 0;
}

static DriverStatus write_reg(uint8_t reg, uint8_t value)
{
    return Bus_WriteReg(address, reg, &value, 1, 10);
}

static DriverStatus read_reg(uint8_t reg, uint8_t *data, uint16_t len)
{
    return Bus_ReadReg(address, reg, data, len, 10);
}

// FIFO 读取中断时可能只弹出了半帧，必须重新对齐才能解释后续数据。
static DriverStatus reset_fifo(void)
{
    reset_history();
    uint8_t ignored;
    if (write_reg(USER_CTRL, 0x00) != DRV_OK ||   // 先停，再复位
        write_reg(USER_CTRL, 0x04) != DRV_OK ||
        read_reg(INT_STATUS, &ignored, 1) != DRV_OK ||
        write_reg(USER_CTRL, 0x40) != DRV_OK) {
        address = 0;  // 总线恢复后需要重新执行 MPU6050_Init
        return DRV_ERROR;
    }
    return DRV_OK;
}

DriverStatus MPU6050_Init(void)
{
    cal_count = 0;  // 每次初始化都重新确定静止基准
    reset_history();
    uint8_t id;
    for (address = 0x68u; address <= 0x69u; ++address) {
        // AD0 改变总线地址，WHO_AM_I 仍应读到 0x68。
        if (read_reg(WHO_AM_I, &id, 1) == DRV_OK && id == 0x68) break;
    }
    if (address > 0x69u || write_reg(PWR_MGMT_1, 0x01) != DRV_OK) {
        address = 0;
        return DRV_ERROR;
    }
    Delay_ms(35);  // 使用 X 轴陀螺仪 PLL，等待时钟稳定
    if (write_reg(PWR_MGMT_2, 0x00) != DRV_OK ||
        write_reg(USER_CTRL, 0x00) != DRV_OK ||
        write_reg(CONFIG_REG, 0x02) != DRV_OK ||  // 加速度低通带宽约 94 Hz
        write_reg(SMPLRT_DIV, 4) != DRV_OK ||     // 1 kHz / (4 + 1) = 200 Hz
        write_reg(GYRO_CONFIG, 0x00) != DRV_OK ||
        write_reg(ACCEL_CONFIG, 0x10) != DRV_OK ||
        write_reg(FIFO_EN, 0x78) != DRV_OK) {     // 三轴加速度、三轴角速度，不含温度
        address = 0;
        return DRV_ERROR;
    }
    return reset_fifo();
}

static int16_t signed_be(const uint8_t *p)
{
    return (int16_t)(((uint16_t)p[0] << 8) | p[1]);
}

int MPU6050_Read(MPU6050_Data *samples, uint8_t capacity)
{
    uint8_t buf[FRAME_BYTES * MPU6050_BATCH_MAX], status;
    if (!address || !samples || !capacity || capacity > MPU6050_BATCH_MAX) return -1;
    if (read_reg(FIFO_COUNT_H, buf, 2) != DRV_OK ||
        read_reg(INT_STATUS, &status, 1) != DRV_OK) {
        reset_history();
        return -1;
    }

    // 预留一帧余量。读写指针一旦失去同步，旧数据不能当成新的撞击峰值。
    unsigned bytes = ((unsigned)buf[0] << 8) | buf[1];
    if ((status & 0x10) || bytes > FIFO_BYTES - FRAME_BYTES) {
        return reset_fifo() == DRV_OK ? -2 : -1;
    }
    int count = (int)(bytes / FRAME_BYTES);  // 未写完的尾帧留给下次
    if (!count) return 0;
    if (count > capacity) count = capacity;
    if (read_reg(FIFO_R_W, buf, (uint16_t)(count * FRAME_BYTES)) != DRV_OK) {
        reset_fifo();
        return -1;
    }
    for (int i = 0; i < count; ++i) {
        const uint8_t *frame = &buf[i * FRAME_BYTES];
        for (int axis = 0; axis < 3; ++axis) {
            // ±8 g 档灵敏度为 4096 LSB/g，先放大到 32 位再做乘法。
            int32_t raw = signed_be(frame + 2 * axis);
            samples[i].accel_mg[axis] = (int16_t)(raw * 1000 / 4096);
            samples[i].gyro_raw[axis] = signed_be(frame + 6 + 2 * axis);
        }
    }
    return count;
}

// 校准阶段只接受接近 1 g、转动小、各轴变化小的样本。若中途移动则重新计数。
// 每一轮的首个样本会覆盖旧的累加值，无需在校准被打断时单独清空数组。
static void calibrate(const MPU6050_Data *sample)
{
    const int16_t *a = sample->accel_mg;
    int32_t magnitude2 = a[0]*a[0] + a[1]*a[1] + a[2]*a[2];
    if (magnitude2 < 850*850 || magnitude2 > 1150*1150) {
        cal_count = 0;
        return;
    }
    for (int i = 0; i < 3; ++i) {
        // ±250 °/s 档每 131 个计数对应 1 °/s，校准期间允许不超过 5 °/s。
        if (abs(sample->gyro_raw[i]) > 5 * 131 ||
            (cal_count && abs(a[i] - cal_sum[i] / (int32_t)cal_count) > 75)) {
            cal_count = 0;
            return;
        }
    }
    for (int i = 0; i < 3; ++i)
        cal_sum[i] = cal_count ? cal_sum[i] + a[i] : a[i];

    if (++cal_count == CAL_SAMPLES) {
        for (int i = 0; i < 3; ++i) offset[i] = cal_sum[i] / CAL_SAMPLES;
    }
}

CarState CarState_Update(void)
{
    if (!g_mpu6050_valid) {
        reset_history();
        return CAR_NO_DATA;
    }
    if (cal_count < CAL_SAMPLES) {
        calibrate(&g_mpu6050_data);
        return cal_count == CAL_SAMPLES ? CAR_STEADY : CAR_CALIBRATING;
    }

    // 以静止读数为零点。窗口初始的 0 代表校准结束前的静止状态。
    int32_t forward = FORWARD_SIGN * (g_mpu6050_data.accel_mg[FORWARD_AXIS] - offset[FORWARD_AXIS]);
    window_sum -= window[window_index];
    window[window_index] = (int16_t)forward;
    window_sum += forward;
    window_index = (window_index + 1) % DRIVE_WINDOW;

    // 直接比较总和，避免均值取整。60～120 mg 的过渡区保持原状态，减少显示跳变。
    if (window_sum >= DRIVE_MG * DRIVE_WINDOW) drive_state = CAR_SPEED_UP;
    else if (window_sum <= -DRIVE_MG * DRIVE_WINDOW) drive_state = CAR_BRAKE;
    else if (abs(window_sum) < STEADY_MG * DRIVE_WINDOW) drive_state = CAR_STEADY;
    return drive_state;
}

bool Collision_Detect(void)
{
    if (!g_mpu6050_valid || cal_count < CAL_SAMPLES) {
        hit_count = 0;
        return false;
    }

    // 冲击检测使用当前帧，避免 32 点平均削弱瞬间峰值。
    // 驱动量程 ±8 g，扣除静止基准后，三轴平方和仍在 int32_t 的范围内。
    int32_t dx = g_mpu6050_data.accel_mg[0] - offset[0];
    int32_t dy = g_mpu6050_data.accel_mg[1] - offset[1];
    int32_t dz = g_mpu6050_data.accel_mg[2] - offset[2];
    int32_t xy2 = dx * dx + dy * dy;
    int32_t total2 = xy2 + dz * dz;

    // 同一帧须同时满足两项阈值。比较平方值可省去开方。
    if (total2 < IMPACT_MG * IMPACT_MG || xy2 < IMPACT_XY_MG * IMPACT_XY_MG) {
        hit_count = 0;
        return false;
    }
    if (hit_count >= 2) return false;  // 连续超限期间不重复上报
    ++hit_count;
    return hit_count == 2;
}
