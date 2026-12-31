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
    GPIO_SetBits(BUZZER_GPIO_Port, BUZZER_Pin);
}

void Buzzer_Off(void)
{
    duration = 0;
    GPIO_ResetBits(BUZZER_GPIO_Port, BUZZER_Pin);
}

void Buzzer_Beep(uint32_t ms)
{
    if (ms == 0) {
        Buzzer_Off();
        return;
    }
    Buzzer_On();
    started = Tick_Millis();
    duration = ms;
}

void Buzzer_Update(void)
{
    // 无符号减法允许毫秒计数在鸣叫期间从最大值回绕到 0。
    if (duration && Tick_Millis() - started >= duration) Buzzer_Off();
}
