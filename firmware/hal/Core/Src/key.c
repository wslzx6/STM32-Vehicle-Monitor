#include "key.h"
#include "main.h"
#include <stdbool.h>

enum { K1 = 1, K2 = 2, K3 = 4 };
static volatile bool sw203_edge;
static uint8_t raw, stable;            // 最近一次读数、消抖后的读数
static uint32_t changed, pressed_at;   // 电平变化时间、稳定按下时间
static bool blocked;                   // 等到所有键松开后再接受下一次操作

/* CubeMX 的 EXTI9_5_IRQHandler 已调用 HAL_GPIO_EXTI_IRQHandler。
 * 这里只记录 PA5 下降沿。中断中不延时、不访问 I2C，也不直接解除报警。 */
void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    if (pin == SW203_Pin) sw203_edge = true;
}

static uint8_t read_keys(void)
{
    uint8_t keys = 0;
    if (HAL_GPIO_ReadPin(SW201_GPIO_Port, SW201_Pin) == GPIO_PIN_RESET) keys |= K1;
    if (HAL_GPIO_ReadPin(SW202_GPIO_Port, SW202_Pin) == GPIO_PIN_RESET) keys |= K2;

    // PA5 只在按下时触发中断。检测到下降沿后继续读电平，直到确认松手。
    if (sw203_edge || ((raw | stable) & K3)) {
        sw203_edge = false;
        if (HAL_GPIO_ReadPin(SW203_GPIO_Port, SW203_Pin) == GPIO_PIN_RESET) keys |= K3;
    }
    return keys;
}

void Key_Init(void)
{
    sw203_edge = true;  // 即使上电时已经按下，也检查一次 PA5
    raw = stable = read_keys();
    blocked = (raw != 0);
    changed = pressed_at = HAL_GetTick();
}

KeyEvent Key_Scan(void)
{
    uint32_t now = HAL_GetTick();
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
