#pragma once

#include "stm32f10x.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// DRV_BUSY 表示正在等待测量或显示器还需要分批更新，主循环可以先处理其他任务。
typedef enum {
    DRV_OK, DRV_ERROR, DRV_BUSY, DRV_TIMEOUT
} DriverStatus;

#define LED_RED_Pin GPIO_Pin_0
#define LED_RED_GPIO_Port GPIOA
#define LED_BLUE_Pin GPIO_Pin_1
#define LED_BLUE_GPIO_Port GPIOA
#define LED_GREEN_Pin GPIO_Pin_2
#define LED_GREEN_GPIO_Port GPIOA
#define SW201_Pin GPIO_Pin_3
#define SW201_GPIO_Port GPIOA
#define SW202_Pin GPIO_Pin_4
#define SW202_GPIO_Port GPIOA
#define SW203_Pin GPIO_Pin_5
#define SW203_GPIO_Port GPIOA
#define BUZZER_Pin GPIO_Pin_6
#define BUZZER_GPIO_Port GPIOA

uint32_t Tick_Millis(void);
void Delay_ms(uint32_t ms);
void Error_Handler(void);
