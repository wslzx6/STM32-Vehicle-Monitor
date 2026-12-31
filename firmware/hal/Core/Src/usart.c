/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    usart.c
  * @brief   This file provides code for the configuration
  *          of the USART instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "usart.h"

/* USER CODE BEGIN 0 */
#include "rtc.h"
#include <stdio.h>
#include <string.h>

/* 每个 # 代表一位数字。固定前两位为 20，年份范围是 2000~2099。 */
#define TIME_PATTERN  "TIME 20##/##/## ##:##:##"
#define LINE_COUNT    4U

typedef struct
{
  char text[sizeof(TIME_PATTERN)];  // 24 个命令字符，末尾再留一位给 '\0'
} CommandLine;

/* 中断往 write_pos 写，主循环从 read_pos 取。两个下标相等表示没有完整命令。
 * 预留一行供中断接收新字符，所以最多可以暂存 3 条完整命令。 */
static volatile CommandLine lines[LINE_COUNT];
static volatile unsigned write_pos, read_pos;
static uint8_t rx_byte;     // HAL 每次收到的一个字节
static unsigned rx_len;     // 当前行已收到的字符数
static bool bad_line;       // 当前行过长或接收出错，换行前不再信任这一行
static bool synced;         // 本次上电后，RTC 日期和时间是否都已成功写入
/* USER CODE END 0 */

UART_HandleTypeDef huart1;

/* USART1 init function */

void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

void HAL_UART_MspInit(UART_HandleTypeDef* uartHandle)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};
  if(uartHandle->Instance==USART1)
  {
  /* USER CODE BEGIN USART1_MspInit 0 */

  /* USER CODE END USART1_MspInit 0 */
    /* USART1 clock enable */
    __HAL_RCC_USART1_CLK_ENABLE();

    __HAL_RCC_GPIOA_CLK_ENABLE();
    /**USART1 GPIO Configuration
    PA9     ------> USART1_TX
    PA10     ------> USART1_RX
    */
    GPIO_InitStruct.Pin = GPIO_PIN_9;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = GPIO_PIN_10;
    GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* USART1 interrupt Init */
    HAL_NVIC_SetPriority(USART1_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
  /* USER CODE BEGIN USART1_MspInit 1 */

  /* USER CODE END USART1_MspInit 1 */
  }
}

void HAL_UART_MspDeInit(UART_HandleTypeDef* uartHandle)
{

  if(uartHandle->Instance==USART1)
  {
  /* USER CODE BEGIN USART1_MspDeInit 0 */

  /* USER CODE END USART1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_USART1_CLK_DISABLE();

    /**USART1 GPIO Configuration
    PA9     ------> USART1_TX
    PA10     ------> USART1_RX
    */
    HAL_GPIO_DeInit(GPIOA, GPIO_PIN_9|GPIO_PIN_10);

    /* USART1 interrupt DeInit */
    HAL_NVIC_DisableIRQ(USART1_IRQn);
  /* USER CODE BEGIN USART1_MspDeInit 1 */

  /* USER CODE END USART1_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */
/* 串口助手选择 ASCII，行尾可用 CR、LF 或 CRLF。
 * 发送 TIME 2026/12/24 18:30:00 设置时间，返回 OK 或 ERR。
 * 发送 TIME? 查询时间，未校时返回 UNSYNCED。建议收到回复后再发下一条。 */
bool TimeSync_Init(void)
{
  // 清除上电期间可能产生的溢出标志。收到一个字节后，HAL 会调用接收回调。
  __HAL_UART_CLEAR_OREFLAG(&huart1);
  return HAL_UART_Receive_IT(&huart1, &rx_byte, 1) == HAL_OK;
}

bool TimeSync_IsSynced(void)
{
  return synced;
}

/* 中断里只收字符、分行。日期检查、读写 RTC 和发送回复都交给主循环。 */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *uart)
{
  if (uart != &huart1 || uart->ErrorCode != HAL_UART_ERROR_NONE)
    return;  // 出错时由 HAL_UART_ErrorCallback 恢复接收

  if (rx_byte != '\r' && rx_byte != '\n')
  {
    // 不允许把超长命令截断成合法时间，也不接受内嵌的字符串结束符。
    if (rx_len < sizeof(TIME_PATTERN) - 1 && rx_byte >= ' ' && rx_byte <= '~')
      lines[write_pos].text[rx_len++] = (char)rx_byte;
    else
      bad_line = true;
  }
  else if (rx_len > 0 || bad_line)  // 忽略空行，连续的 CR 和 LF 只提交一次
  {
    unsigned next = (write_pos + 1) % LINE_COUNT;
    if (next != read_pos)
    {
      // 错误行交给主循环按空字符串处理，统一回复 ERR。
      lines[write_pos].text[bad_line ? 0 : rx_len] = '\0';
      write_pos = next;  // 先补好结束符，再通知主循环这一行已收完
    }
    // 队满时丢弃刚收到的整行，保护尚未处理的命令。
    rx_len = 0;
    bad_line = false;
  }

  // 一次接收请求只收一个字节，必须再次开启接收才能拿到下一个字符。
  HAL_UART_Receive_IT(uart, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *uart)
{
  if (uart != &huart1)
    return;

  bad_line = true;  // 串口出错后，本行可能缺字节，等下一个换行符再重新开始
  if (uart->RxState == HAL_UART_STATE_READY)
    HAL_UART_Receive_IT(uart, &rx_byte, 1);
}

/* 调用前已经检查过数字。比如 "23" 的十位乘 10 加上个位，得到整数 23。 */
static uint8_t TwoDigits(const char *p)
{
  return (uint8_t)((p[0] - '0') * 10 + (p[1] - '0'));
}

static bool SetClock(const char *line)
{
  // 逐位和模板比对。数字位置只能填 0~9，其余位置必须与命令格式完全一致。
  if (strlen(line) != sizeof(TIME_PATTERN) - 1)
    return false;
  for (unsigned i = 0; i < sizeof(TIME_PATTERN) - 1; ++i)
  {
    if (TIME_PATTERN[i] == '#')
    {
      if (line[i] < '0' || line[i] > '9')
        return false;
    }
    else if (line[i] != TIME_PATTERN[i])
      return false;
  }

  // 下标从 0 开始。RTC 用两位年份，例如 2026 年存入 26，星期由 HAL 计算。
  RTC_DateTypeDef date = {0};
  RTC_TimeTypeDef time = {0};
  date.Year    = TwoDigits(line + 7);
  date.Month   = TwoDigits(line + 10);
  date.Date    = TwoDigits(line + 13);
  time.Hours   = TwoDigits(line + 16);
  time.Minutes = TwoDigits(line + 19);
  time.Seconds = TwoDigits(line + 22);

  if (date.Month < 1 || date.Month > 12 || time.Hours > 23 ||
      time.Minutes > 59 || time.Seconds > 59)
    return false;

  // 先检查月份，再用月份查表。2000~2099 年内，年份能被 4 整除就是闰年。
  static const uint8_t days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  unsigned max_day = days[date.Month];
  if (date.Month == 2 && date.Year % 4 == 0)
    ++max_day;
  if (date.Date < 1 || date.Date > max_day)
    return false;

  // 错误输入在上面就已返回，不会改动原来的时间。实际写入失败则需要重新校时。
  synced = HAL_RTC_SetTime(&hrtc, &time, RTC_FORMAT_BIN) == HAL_OK &&
           HAL_RTC_SetDate(&hrtc, &date, RTC_FORMAT_BIN) == HAL_OK;
  return synced;
}

static const char *QueryClock(void)
{
  static char result[40];  // 中断发送期间仍要用到这段文字，不能用局部临时数组
  RTC_TimeTypeDef time;
  if (!synced)
    return "UNSYNCED\r\n";
  if (HAL_RTC_GetTime(&hrtc, &time, RTC_FORMAT_BIN) != HAL_OK)
    return "ERR\r\n";

  // STM32F1 的 GetTime 同时更新软件日期。用同一次读取的日期，避免跨午夜时错一天。
  RTC_DateTypeDef date = hrtc.DateToUpdate;
  snprintf(result, sizeof(result), "TIME %04u/%02u/%02u %02u:%02u:%02u\r\n",
           2000U + date.Year, (unsigned)date.Month, (unsigned)date.Date,
           (unsigned)time.Hours, (unsigned)time.Minutes, (unsigned)time.Seconds);
  return result;
}

void TimeSync_Poll(void)
{
  // 没有完整命令，或者上一次回复还没发完，就先返回，让主循环继续处理传感器。
  if (read_pos == write_pos || huart1.gState != HAL_UART_STATE_READY)
    return;

  // 先复制整行，再释放队列中的位置。这样接收中断不会改写正在解析的命令。
  CommandLine line = lines[read_pos];
  read_pos = (read_pos + 1) % LINE_COUNT;

  const char *reply;
  if (strcmp(line.text, "TIME?") == 0)
    reply = QueryClock();
  else
    reply = SetClock(line.text) ? "OK\r\n" : "ERR\r\n";

  HAL_UART_Transmit_IT(&huart1, (uint8_t *)reply, (uint16_t)strlen(reply));
}
/* USER CODE END 1 */

