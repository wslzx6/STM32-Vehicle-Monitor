#include "stm32f10x_it.h"
#include "main.h"
#include "tim.h"
#include "usart.h"

static volatile uint32_t millis;

void SysTick_Handler(void)
{
    ++millis;
}

uint32_t Tick_Millis(void)
{
    return millis;
}

// 仅传感器和屏幕初始化时等待上电稳定。用无符号差值处理计数回绕。
void Delay_ms(uint32_t ms)
{
    uint32_t start = Tick_Millis();
    while (Tick_Millis() - start < ms) {}
}

void TIM1_UP_IRQHandler(void) { Timer_UpdateIRQ(TIM1); }
void TIM2_IRQHandler(void)    { Timer_UpdateIRQ(TIM2); }
void TIM3_IRQHandler(void)    { Timer_UpdateIRQ(TIM3); }
void TIM4_IRQHandler(void)    { Timer_UpdateIRQ(TIM4); }

void USART1_IRQHandler(void)
{
    Serial_HandleIRQ();
}

void NMI_Handler(void)        { Error_Handler(); }
void HardFault_Handler(void)  { Error_Handler(); }
void MemManage_Handler(void)  { Error_Handler(); }
void BusFault_Handler(void)   { Error_Handler(); }
void UsageFault_Handler(void) { Error_Handler(); }
