#include "oled.h"
#include "oled_font.h"
#include "i2c.h"
#include "app_data.h"
#include "rtc.h"
#include "usart.h"
#include "flash_storage.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>

enum { PAGES = OLED_HEIGHT / 8, CHUNK = 16, PER_PAGE = OLED_WIDTH / CHUNK };
static uint8_t address;
static uint8_t frame[PAGES][OLED_WIDTH];  // 目标画面
static uint8_t sent[PAGES][OLED_WIDTH];   // 最近一次成功写入的内容
static uint8_t valid[PAGES];              // 每一位对应一块，出错时强制重写
static unsigned next_block;
static bool first_frame;

// 控制字 0x00 后接命令，0x40 后接显示数据，先发送控制字，再连续写入本次数据。
static DriverStatus send(uint8_t control, uint8_t *bytes, uint16_t count)
{
    return Bus_WriteReg(address, control, bytes, count, 10);
}

DriverStatus OLED_Init(void)
{
    uint8_t init[] = {
        0xAE, 0xD5,0x80, 0xA8,0x3F, 0xD3,0, 0x40,  // 关显示，设置时钟、复用比、起始行
        0xA1,0xC8, 0xDA,0x12, 0x81,0x8F,            // 扫描方向、COM 引脚、对比度
        0xD9,0xF1, 0xDB,0x40, 0xA4,0xA6,
#if OLED_SH1106
        0xAD,0x8B                                  // SH1106 内部 DC/DC
#else
        0x8D,0x14, 0x20,0x02                       // SSD1306 电荷泵、页寻址
#endif
    };
    address = 0;
    Delay_ms(100);  // 仅初始化时等待模块上电稳定
    for (unsigned addr = 0x3C; addr <= 0x3D; ++addr) {
        if (Bus_Probe((uint8_t)addr, 2, 10) == DRV_OK) {
            address = (uint8_t)addr;
            break;
        }
    }
    if (!address) return DRV_ERROR;
    DriverStatus ret = send(0x00, init, sizeof init);
    if (ret != DRV_OK) {
        address = 0;
        return ret;
    }
    OLED_Clear();
    memset(valid, 0, sizeof valid);
    next_block = 0;
    first_frame = true;
    return DRV_OK;
}

void OLED_Clear(void)
{
    memset(frame, 0, sizeof frame);
}

void OLED_ClearLine(int row)
{
    if (row < 0 || row >= PAGES / 2) return;
    memset(frame[2 * row], 0, OLED_WIDTH);
    memset(frame[2 * row + 1], 0, OLED_WIDTH);
}

void OLED_DrawPixel(int x, int y, uint8_t on)
{
    if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) return;
    uint8_t bit = (uint8_t)(1u << (y % 8));
    if (on) frame[y / 8][x] |= bit;
    else    frame[y / 8][x] &= (uint8_t)~bit;
}

// 内置字库使用 ASCII 和三字节 UTF-8 字符。缺字显示问号，截断的字符串不会越界。
static const uint16_t *glyph(const uint8_t **cursor, int *width)
{
    const uint8_t *s = *cursor;
    uint8_t c = *s++;
    *width = 6;
    *cursor = s;
    if (c >= 32 && c < 127) return ascii_font[c - 32];
    if ((c & 0xF0) == 0xE0 && (s[0] & 0xC0) == 0x80 && (s[1] & 0xC0) == 0x80) {
        unsigned code = ((c & 15u) << 12) | ((s[0] & 63u) << 6) | (s[1] & 63u);
        *cursor = s + 2;
        for (unsigned i = 0; i < sizeof han_font / sizeof han_font[0]; ++i) {
            if (han_font[i].code == code) {
                *width = 12;
                return han_font[i].cols;
            }
        }
    }
    return ascii_font['?' - 32];
}

void OLED_ShowString(int row, int x, const char *text)
{
    if (!text || row < 0 || row >= PAGES / 2) return;
    const uint8_t *s = (const uint8_t *)text;
    while (*s && x < OLED_WIDTH) {
        int width;
        const uint16_t *columns = glyph(&s, &width);
        for (int i = 0; i < width && x < OLED_WIDTH; ++i, ++x) {
            if (x < 0) continue;
            // 每列 16 个像素，低 8 位对应上页，高 8 位对应下页。
            frame[2 * row][x] = (uint8_t)columns[i];
            frame[2 * row + 1][x] = (uint8_t)(columns[i] >> 8);
        }
    }
}

void OLED_ShowInt(int row, int x, int32_t value)
{
    char text[12];  // 可容纳 -2147483648 和结束符
    char *p = &text[11];
    *p = 0;
    uint32_t n = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
    do {
        *--p = (char)('0' + n % 10);
        n /= 10;
    } while (n);
    if (value < 0) *--p = '-';
    OLED_ShowString(row, x, p);
}

DriverStatus OLED_RefreshStep(void)
{
    if (!address) return DRV_ERROR;
    // 轮转寻找有变化的块，避免左上角频繁变化导致后面的区域一直得不到更新。
    for (unsigned i = 0; i < PAGES * PER_PAGE; ++i) {
        unsigned page = next_block / PER_PAGE;
        unsigned block = next_block % PER_PAGE;
        unsigned x = block * CHUNK;
        uint8_t bit = (uint8_t)(1u << block);
        uint8_t *src = &frame[page][x], *dst = &sent[page][x];
        next_block = (next_block + 1) % (PAGES * PER_PAGE);
        if ((valid[page] & bit) && memcmp(src, dst, CHUNK) == 0) continue;

        unsigned col = x + (OLED_SH1106 ? 2u : 0u);
        uint8_t pos[] = {(uint8_t)(0xB0 | page), (uint8_t)(col & 15), (uint8_t)(0x10 | (col >> 4))};
        DriverStatus ret = send(0x00, pos, sizeof pos);
        if (ret == DRV_OK) ret = send(0x40, src, CHUNK);
        if (ret != DRV_OK) {
            // 部分传输也可能改变屏幕内容，即使画面改回原值也必须重发。
            valid[page] &= (uint8_t)~bit;
            return ret;
        }
        memcpy(dst, src, CHUNK);
        valid[page] |= bit;
        return DRV_BUSY;
    }
    if (first_frame) {
        uint8_t on = 0xAF;
        DriverStatus ret = send(0x00, &on, 1);
        if (ret != DRV_OK) return ret;
        first_frame = false;
    }
    return DRV_OK;
}

// 根据记录类型显示对应的历史记录
static void OLED_ShowHistory(RecordType type)
{
    HistoryRecord record;  // 保存读取出来的一条历史记录

    char buf[24];          // 字符串缓冲区

    // 获取当前类型的历史记录数量
    uint8_t count = Flash_GetRecordCount(type);

    // 如果没有历史记录
    if (count == 0)
    {
        OLED_ShowString(1, 40, "暂无记录");
        return;
    }

    // 依次读取历史记录，最新的记录显示在第一行
    for (uint8_t i = 0; i < count; i++)
    {
        // 读取第 i 条历史记录
        if (!Flash_ReadRecord(type, i, &record))
        {
            OLED_ShowString(i, 0, "读取失败");
            continue;
        }

        //========== 显示日期和时间 ==========

        if (record.time_valid)
        {
            // 格式：年月日 时分秒
            snprintf(buf, sizeof(buf),
                     "%02u%02u%02u %02u%02u%02u",
                     (unsigned)record.year,
                     (unsigned)record.month,
                     (unsigned)record.day,
                     (unsigned)record.hour,
                     (unsigned)record.minute,
                     (unsigned)record.second);

            OLED_ShowString(i, 0, buf);
        }
        else
        {
            // 事件发生时尚未完成串口校时
            OLED_ShowString(i, 0, "未校时");
        }

        //========== 显示记录内容 ==========

        if (type == RECORD_TEMP)
        {
            // 温度数据放大了10倍
            int temp = record.value;

            // 转换成带一位小数的温度字符串
            snprintf(buf, sizeof(buf),
                     "%s%d.%d℃",
                     temp < 0 ? "-" : "",
                     abs(temp) / 10,
                     abs(temp) % 10);

            OLED_ShowString(i, 80, buf);
        }
        else
        {
            // 显示疑似碰撞事件
            OLED_ShowString(i, 80, "疑似碰撞");
        }
    }
}

void OLED_Refresh(void)
{
    OLED_Clear();

    if(g_page == PAGE_MAIN)          // 刷新主页面
    {
        OLED_ShowMainPage();
    }
    else if(g_page == PAGE_AHT20_SETTINGS)  // 刷新 AHT20 设置页面
    {
        OLED_ShowAHT20Settings();
    }
    else if(g_page == PAGE_AHT20_Record)  // 刷新 AHT20 数据页面
    {
        OLED_ShowAHT20Record();
    }
    else if(g_page == PAGE_CLASH_Record)  // 刷新 碰撞 数据页面
    {
        OLED_ShowClashRecord();
    }
    else if(g_page == PAGE_CLASH)  // 刷新 碰撞 设置页面
    {
        OLED_ShowClash();
    }
    else if(g_page == PAGE_MPU6050_DATA)  // 刷新 MPU6050 数据页面
    {
        OLED_ShowMPU6050Data();
    }
}

void OLED_ShowMainPage(void)
{
    char oled_buf[32];

    ClockTime time;
    ClockDate date;

    //========== 第一行：日期和时间 ==========
    if (TimeSync_IsSynced())
    {
        if (RTC_ReadClock(&date, &time))
        {

            snprintf(oled_buf, sizeof(oled_buf),
                    "%04u/%02u/%02u %02u:%02u:%02u",
                    2000U + date.Year,
                    (unsigned)date.Month,
                    (unsigned)date.Date,
                    (unsigned)time.Hours,
                    (unsigned)time.Minutes,
                    (unsigned)time.Seconds);

            OLED_ShowString(0, 0, oled_buf);
        }
        else
        {
            OLED_ShowString(0, 0, "RTC ERR");
        }
    }
    else
    {
        OLED_ShowString(0, 46, "未校时");
    }

    //========== 第二、三行：温湿度 ==========

    if (g_aht20_valid)
    {
        int temp = g_aht20_data.temperature_x10;
        int hum  = g_aht20_data.humidity_x10;

        // 显示温度，保留一位小数
        snprintf(oled_buf, sizeof(oled_buf),
                "温度  %s%d.%d℃",
                temp < 0 ? "-" : "",
                abs(temp) / 10,
                abs(temp) % 10);

        OLED_ShowString(1, 0, oled_buf);

        // 显示湿度，保留一位小数
        snprintf(oled_buf, sizeof(oled_buf),
                "湿度  %d.%d%%",
                hum / 10,
                hum % 10);

        OLED_ShowString(2, 0, oled_buf);
    }
    else
    {
        OLED_ShowString(1, 0, "温度  --.-℃");
        OLED_ShowString(2, 0, "湿度  --.-%");
    }

    //========== 第四行：车辆行驶状态 ==========

    OLED_ShowString(3, 0, "行驶状态");

    switch (g_car_state)
    {
        case CAR_CALIBRATING:
            OLED_ShowString(3, 60, "校准中");
            break;

        case CAR_STEADY:
            OLED_ShowString(3, 60, "平稳");
            break;

        case CAR_SPEED_UP:
            OLED_ShowString(3, 60, "加速");
            break;

        case CAR_BRAKE:
            OLED_ShowString(3, 60, "刹车");
            break;

        case CAR_NO_DATA:
        default:
            OLED_ShowString(3, 60, "暂无");
            break;
    }
}

void OLED_ShowAHT20Settings(void)
{
    // 显示选中项光标
    OLED_ShowString(g_setting_item, 0, ">");

    // 一级温度
    OLED_ShowString(0, 12, "一级温度");
    OLED_ShowInt(0, 78, edit_settings.temp_warning);
    OLED_ShowString(0, 102, "℃");

    // 二级温度
    OLED_ShowString(1, 12, "二级温度");
    OLED_ShowInt(1, 78, edit_settings.temp_alarm);
    OLED_ShowString(1, 102, "℃");

    // 湿度上限
    OLED_ShowString(2, 12, "湿度上限");
    OLED_ShowInt(2, 78, edit_settings.hum_high);
    OLED_ShowString(2, 102, "%");

    // 湿度下限
    OLED_ShowString(3, 12, "湿度下限");
    OLED_ShowInt(3, 78, edit_settings.hum_low);
    OLED_ShowString(3, 102, "%");
}

void OLED_ShowAHT20Record(void)
{
    OLED_ShowHistory(RECORD_TEMP);
}

void OLED_ShowClashRecord(void)
{
    OLED_ShowHistory(RECORD_COLLISION);
}

void OLED_ShowClash(void)
{
    ClockTime time;
    char oled_buf[16];

    // 每行宽 128 像素，汉字占 12 像素，英文和空格占 6 像素。
    OLED_ShowString(0, 34, "!! 警告 !!");
    OLED_ShowString(1, 40, "疑似碰撞");

    // 第三行显示实时走动的时钟，碰撞发生时间在历史记录页查看。
    if (!TimeSync_IsSynced())
    {
        OLED_ShowString(2, 46, "未校时");
    }
    else if (!RTC_ReadClock(NULL, &time))
    {
        OLED_ShowString(2, 43, "RTC ERR");
    }
    else
    {
        snprintf(oled_buf, sizeof(oled_buf), "RTC %02u:%02u:%02u",
                 (unsigned)time.Hours, (unsigned)time.Minutes, (unsigned)time.Seconds);
        OLED_ShowString(2, 28, oled_buf);
    }

    // 这里只显示操作提示，长按判断和解除报警由主循环处理。
    OLED_ShowString(3, 7, "长按 SW203 解除警报");
}

// 将该方向的加速度居中显示。ASCII 字符宽 6 像素，起点向左移半个字符串宽度。
static void OLED_ShowAccelValue(int row, int center, const char *label, int mg)
{
    char text[16];
    if (g_mpu6050_valid)
        snprintf(text, sizeof(text), "%s%dmg", label, mg > 0 ? mg : 0);
    else
        snprintf(text, sizeof(text), "%s--mg", label);

    OLED_ShowString(row, center - 3 * (int)strlen(text), text);
}

void OLED_ShowMPU6050Data(void)
{
    // 俯视小车，车头朝上。只画左半边，右半边沿屏幕中线镜像。
    // 每个 # 对应一个亮点，整个车身宽 18 像素，高 28 像素。
    static const char car[28][10] = {
        "....#####",
        "...######",
        "..#..####",  // 前灯
        "..#######",
        "..#######",
        "..#######",
        "..###....",  // 前挡风玻璃
        "..##.....",
        "..##.....",
        ".####....",
        "##.##....",  // 后视镜
        "..#.#####",
        "..#..####",
        "..#..####",
        "..#..####",
        "..#######",
        "..#..####",
        "..#..####",
        "..#..####",
        "..#.#####",
        "..###....",  // 后窗
        "..##.....",
        "..##.....",
        "..#######",
        "..#######",
        "..#...###",  // 尾灯
        "..#######",
        "...######"
    };

    for (int row = 0; row < 28; ++row)
    {
        for (int col = 0; col < 9; ++col)
        {
            if (car[row][col] == '#')
            {
                OLED_DrawPixel(55 + col, 18 + row, 1);
                OLED_DrawPixel(72 - col, 18 + row, 1);
            }
        }
    }

    // 模块正面朝上，+X 朝车头，+Y 朝车左。直接使用 X、Y 轴读数，1000 mg = 1 g。
    // 例如 X = -240 mg，前方显示 0 mg，后方显示 240 mg。
    int x = g_mpu6050_data.accel_mg[0];
    int y = g_mpu6050_data.accel_mg[1];
    OLED_ShowAccelValue(0, 64, "+X ",  x);
    OLED_ShowAccelValue(3, 64, "-X ", -x);
    OLED_ShowString(1, 16, "+Y");
    OLED_ShowString(1, 100, "-Y");
    OLED_ShowAccelValue(2, 22,  "",  y);
    OLED_ShowAccelValue(2, 106, "", -y);

    // 在有加速度的方向画实心三角。先画文字，再画箭头，避免字模覆盖箭头。
    if (!g_mpu6050_valid) return;
    for (int i = 0; i < 4; ++i)
    {
        for (int j = -i; j <= i; ++j)
        {
            if (x > 0) OLED_DrawPixel(64 + j, 13 + i, 1);
            if (x < 0) OLED_DrawPixel(64 + j, 50 - i, 1);
            if (y > 0) OLED_DrawPixel(45 + i, 32 + j, 1);
            if (y < 0) OLED_DrawPixel(82 - i, 32 + j, 1);
        }
    }
}
