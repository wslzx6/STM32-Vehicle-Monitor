#pragma once
#include <stdint.h>

/* PA6 高电平驱动有源蜂鸣器。所有接口在主循环调用。 */
void Buzzer_Init(void);
void Buzzer_On(void);                // 持续鸣叫，取消之前的定时
void Buzzer_Off(void);               // 立即停止，取消之前的定时
void Buzzer_Beep(uint32_t ms);       // 从本次调用开始计时，0 表示停止
void Buzzer_Update(void);            // 短鸣期间每轮调用，到期自动关闭
