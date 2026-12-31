#pragma once
#include <stdint.h>

/* 三色灯各占一位，允许用 | 同时选中多盏。先初始化 GPIO。 */
enum {
    LED_RED   = 1u,
    LED_BLUE  = 2u,
    LED_GREEN = 4u,
    LED_ALL   = LED_RED | LED_BLUE | LED_GREEN
};

void LED_Init(void);                // 全灭
void LED_On(uint8_t mask);          // 仅点亮选中的灯
void LED_Off(uint8_t mask);         // 仅熄灭选中的灯
void LED_Toggle(uint8_t mask);      // 翻转选中的灯
void LED_Set(uint8_t mask);         // 覆盖全部灯的状态，传 0 全灭
