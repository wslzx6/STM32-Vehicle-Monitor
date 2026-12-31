#pragma once
#include "main.h"

void Serial_Init(void);
void Serial_HandleIRQ(void);
void Serial_WriteInitMessage(const char *message);
bool TimeSync_Init(void);
void TimeSync_Poll(void);
bool TimeSync_IsSynced(void);
