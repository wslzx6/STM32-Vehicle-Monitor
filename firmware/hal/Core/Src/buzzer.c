#include "buzzer.h"
#include "main.h"

static uint32_t started;
static uint32_t duration;  // 0 表示没有待处理的定时关闭任务

void Buzzer_Init(void)
{
    Buzzer_Off();
}

void Buzzer_On(void)
{
    duration = 0;
    HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_SET);
}

void Buzzer_Off(void)
{
    duration = 0;
    HAL_GPIO_WritePin(BUZZER_GPIO_Port, BUZZER_Pin, GPIO_PIN_RESET);
}

void Buzzer_Beep(uint32_t ms)
{
    if (ms == 0) {
        Buzzer_Off();
        return;
    }
    Buzzer_On();
    started = HAL_GetTick();
    duration = ms;
}

void Buzzer_Update(void)
{
    // 无符号减法允许毫秒计数在鸣叫期间从最大值回绕到 0。
    if (duration && HAL_GetTick() - started >= duration) Buzzer_Off();
}
