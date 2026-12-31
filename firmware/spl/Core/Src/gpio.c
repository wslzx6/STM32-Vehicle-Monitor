#include "gpio.h"

// 全部分配为抢占优先级，数值越小优先级越高。
void Board_EnableIRQ(IRQn_Type irq, uint8_t priority)
{
    NVIC_InitTypeDef config;
    config.NVIC_IRQChannel = (uint8_t)irq;
    config.NVIC_IRQChannelPreemptionPriority = priority;
    config.NVIC_IRQChannelSubPriority = 0;
    config.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&config);
}

void Board_GPIO_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                           RCC_APB2Periph_AFIO, ENABLE);
    GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);  // 保留 SWD

    // 输出为高电平有效。先清输出锁存器，再切换为推挽输出，避免上电误鸣。
    gpio.GPIO_Pin = LED_RED_Pin | LED_BLUE_Pin | LED_GREEN_Pin | BUZZER_Pin;
    GPIO_ResetBits(GPIOA, gpio.GPIO_Pin);
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(GPIOA, &gpio);

    // 载板有外部上拉，按下为低电平。三个按键均由主循环轮询。
    gpio.GPIO_Pin = SW201_Pin | SW202_Pin | SW203_Pin;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);
}
