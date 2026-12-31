#include "key.h"
#include "main.h"
#include <stdbool.h>

enum { K1 = 1, K2 = 2, K3 = 4 };
static uint8_t raw, stable;            // 最近一次读数、消抖后的读数
static uint32_t changed, pressed_at;   // 电平变化时间、稳定按下时间
static bool blocked;                   // 等到所有键松开后再接受下一次操作

// 三个按键都由主循环轮询。每次采样都读取 PA3、PA4、PA5，低电平表示按下。
static uint8_t read_keys(void)
{
    uint8_t keys = 0;
    if (GPIO_ReadInputDataBit(SW201_GPIO_Port, SW201_Pin) == Bit_RESET) keys |= K1;
    if (GPIO_ReadInputDataBit(SW202_GPIO_Port, SW202_Pin) == Bit_RESET) keys |= K2;
    if (GPIO_ReadInputDataBit(SW203_GPIO_Port, SW203_Pin) == Bit_RESET) keys |= K3;
    return keys;
}

void Key_Init(void)
{
    raw = stable = read_keys();
    blocked = (raw != 0);
    changed = pressed_at = Tick_Millis();
}

KeyEvent Key_Scan(void)
{
    uint32_t now = Tick_Millis();
    uint8_t keys = read_keys();
    if (keys != raw) {
        raw = keys;
        changed = now;
    }
    if (now - changed < KEY_DEBOUNCE_MS) return KEY_NONE;

    if (stable != raw) {
        uint8_t previous = stable;
        stable = raw;
        if (stable == 0) {
            bool report = !blocked;
            blocked = false;
            if (!report) return KEY_NONE;
            if (previous == K1) return KEY_SW201_SHORT;
            if (previous == K2) return KEY_SW202_SHORT;
            return KEY_SW203_SHORT;
        }
        // 换键未松开，或同时有多个置位，均忽略到全部释放。
        if (previous || (stable & (stable - 1u))) blocked = true;
        pressed_at = now;
    }
    if (!stable || blocked || now - pressed_at < KEY_LONG_MS) return KEY_NONE;
    blocked = true;
    if (stable == K1) return KEY_SW201_LONG;
    if (stable == K2) return KEY_SW202_LONG;
    return KEY_SW203_LONG;
}
