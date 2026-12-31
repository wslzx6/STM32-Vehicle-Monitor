#pragma once
#include "main.h"

void Timers_Init(void);
void Timers_Start(void);
void Timer_UpdateIRQ(TIM_TypeDef *timer);
