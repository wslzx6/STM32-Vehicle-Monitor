#pragma once
#include "main.h"

#define OLED_WIDTH  128
#define OLED_HEIGHT 64
#ifndef OLED_SH1106
#define OLED_SH1106 0  // 默认 SSD1306，使用 SH1106 模块时改为 1
#endif

/* 在 Bus_Init 之后调用，探测 0x3C / 0x3D。首帧写完后自动点亮。 */
DriverStatus OLED_Init(void);

/* 以下绘图函数只修改内存，不访问 I2C。更新页面时可先 Clear 再重绘。 */
void OLED_Clear(void);
void OLED_DrawPixel(int x, int y, uint8_t on);
void OLED_ClearLine(int row);  // 0～3 行，每行高 16 像素
/* x 为起始像素列，允许负值。ASCII 宽 6，字库内 UTF-8 汉字宽 12，超出右边界截断。 */
void OLED_ShowString(int row, int x, const char *text);
void OLED_ShowInt(int row, int x, int32_t value);

/* 在主循环反复调用，每次最多写 16 字节像素。DRV_BUSY 表示还需继续，
 * DRV_OK 表示画面已同步，通信错误会保留待写块，允许重试。
 * TIM4 每 200 ms 通知重绘内容，传输步骤不必等待下一个 TIM4 周期。 */
DriverStatus OLED_RefreshStep(void);

// 在主循环反复调用，先 Clear 再绘制各行内容，最后通知 OLED_RefreshStep 发送。
void OLED_Refresh(void);

void OLED_ShowMainPage(void);
void OLED_ShowAHT20Settings(void);
void OLED_ShowAHT20Record(void);
void OLED_ShowClash(void);
void OLED_ShowClashRecord(void);
void OLED_ShowMPU6050Data(void);
