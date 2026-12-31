#include "tim.h"
#include "gpio.h"
#include "app_data.h"

// 两条 APB 上的定时器时钟都是 72 MHz。除以 7200 后每计数一次为 0.1 ms。
static void SetupTimer(TIM_TypeDef *timer, uint16_t period, IRQn_Type irq, uint8_t priority)
{
    TIM_TimeBaseInitTypeDef config;
    TIM_TimeBaseStructInit(&config);
    config.TIM_Prescaler = 7199;
    config.TIM_Period = period;
    config.TIM_CounterMode = TIM_CounterMode_Up;
    config.TIM_ClockDivision = TIM_CKD_DIV1;
    config.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit(timer, &config);

    // 装载预分频值也会触发更新，先清掉标志，避免启动后立即多计一次。
    TIM_ClearITPendingBit(timer, TIM_IT_Update);
    TIM_ITConfig(timer, TIM_IT_Update, ENABLE);
    Board_EnableIRQ(irq, priority);
}

void Timers_Init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_TIM1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2 | RCC_APB1Periph_TIM3 |
                           RCC_APB1Periph_TIM4, ENABLE);

    SetupTimer(TIM1, 1999,  TIM1_UP_IRQn, 6);  // 200 ms，LED 和蜂鸣器
    SetupTimer(TIM2, 49,    TIM2_IRQn,    2);  // 5 ms，MPU6050
    SetupTimer(TIM3, 19999, TIM3_IRQn,    3);  // 2 s，AHT20
    SetupTimer(TIM4, 1999,  TIM4_IRQn,    4);  // 200 ms，OLED
}

void Timers_Start(void)
{
    TIM_Cmd(TIM1, ENABLE);
    TIM_Cmd(TIM2, ENABLE);
    TIM_Cmd(TIM3, ENABLE);
    TIM_Cmd(TIM4, ENABLE);
}

// 中断只清标志并累计次数，采集、绘图和报警判断都由主循环执行。
void Timer_UpdateIRQ(TIM_TypeDef *timer)
{
    if (TIM_GetITStatus(timer, TIM_IT_Update) == RESET) return;
    TIM_ClearITPendingBit(timer, TIM_IT_Update);

    if      (timer == TIM1) ++g_tim1_ticks;
    else if (timer == TIM2) ++g_tim2_ticks;
    else if (timer == TIM3) ++g_tim3_ticks;
    else if (timer == TIM4) ++g_tim4_ticks;
}
