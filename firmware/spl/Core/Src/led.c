#include "led.h"
#include "main.h"

/* PA0、PA1、PA2 同属 GPIOA，高电平点亮。只操作灯的引脚，不影响 PA6 蜂鸣器。 */
static uint16_t pins(uint8_t mask)
{
    uint16_t result = 0;
    if (mask & LED_RED)   result |= LED_RED_Pin;
    if (mask & LED_BLUE)  result |= LED_BLUE_Pin;
    if (mask & LED_GREEN) result |= LED_GREEN_Pin;
    return result;
}

void LED_Init(void)
{
    LED_Off(LED_ALL);
}

void LED_On(uint8_t mask)
{
    uint16_t selected = pins(mask);
    if (selected) GPIO_SetBits(GPIOA, selected);
}

void LED_Off(uint8_t mask)
{
    uint16_t selected = pins(mask);
    if (selected) GPIO_ResetBits(GPIOA, selected);
}

void LED_Toggle(uint8_t mask)
{
    uint16_t selected = pins(mask);
    // 只操作被选中的灯，避免改写同端口的蜂鸣器和其他 GPIO。
    uint16_t on = GPIO_ReadOutputData(GPIOA) & selected;
    if (on) GPIO_ResetBits(GPIOA, on);
    if (selected != on) GPIO_SetBits(GPIOA, selected & (uint16_t)~on);
}

void LED_Set(uint8_t mask)
{
    LED_Off((uint8_t)~mask);
    LED_On(mask);
}
