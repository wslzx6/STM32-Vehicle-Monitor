#include "usart.h"
#include "gpio.h"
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
static unsigned rx_len;     // 当前行已收到的字符数
static bool bad_line;       // 当前行过长或接收出错，换行前不再信任这一行
static bool synced;         // 本次上电后，RTC 日期和时间是否都已成功写入

// 发送缓冲区由静态字符串或 QueryClock 的静态数组提供，发送完成前不覆盖它。
static const char * volatile tx;

void Serial_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef config;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_9;  // TX
    gpio.GPIO_Mode = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);
    gpio.GPIO_Pin = GPIO_Pin_10; // RX
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    USART_StructInit(&config);
    config.USART_BaudRate = 115200;
    config.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART1, &config);
    USART_Cmd(USART1, ENABLE);
    Board_EnableIRQ(USART1_IRQn, 5);
}

// 仅初始化时报错使用。正常运行中的串口回复由发送中断完成。
void Serial_WriteInitMessage(const char *message)
{
    uint32_t start = Tick_Millis();
    while (*message) {
        while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET) {
            if (Tick_Millis() - start >= 20U) return;
        }
        USART_SendData(USART1, (uint8_t)*message++);
    }
}

bool TimeSync_Init(void)
{
    // 顺序读取 SR 和 DR 清除上电期间可能出现的接收溢出。
    (void)USART1->SR;
    (void)USART_ReceiveData(USART1);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    return (USART1->CR1 & USART_CR1_RXNEIE) != 0;
}

bool TimeSync_IsSynced(void)
{
    return synced;
}

// 中断只接收字符、分行，日期检查和 RTC 操作在主循环中完成。
static void AcceptByte(uint8_t rx_byte)
{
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

}

void Serial_HandleIRQ(void)
{
    uint16_t flags = USART1->SR;
    const uint16_t errors = USART_SR_ORE | USART_SR_NE | USART_SR_FE | USART_SR_PE;
    if (flags & (USART_SR_RXNE | errors)) {
        uint8_t byte = (uint8_t)USART_ReceiveData(USART1);
        if (flags & errors) bad_line = true;
        else AcceptByte(byte);
    }

    // TXE 表示数据寄存器空，可以写入下一个字符。
    if (USART_GetITStatus(USART1, USART_IT_TXE) != RESET) {
        if (tx && *tx) {
            USART_SendData(USART1, (uint8_t)*tx);
            ++tx;
        } else {
            USART_ITConfig(USART1, USART_IT_TXE, DISABLE);
            tx = NULL;
        }
    }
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

  // 下标从 0 开始。RTC 用两位年份，例如 2026 年存入 26。
  ClockDate date = {0};
  ClockTime time = {0};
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
  synced = RTC_SetClock(&date, &time);
  return synced;
}

static const char *QueryClock(void)
{
  static char result[40];  // 中断发送期间仍要用到这段文字，不能用局部临时数组
  ClockTime time;
  if (!synced)
    return "UNSYNCED\r\n";
  ClockDate date;
  if (!RTC_ReadClock(&date, &time))
    return "ERR\r\n";

  snprintf(result, sizeof(result), "TIME %04u/%02u/%02u %02u:%02u:%02u\r\n",
           2000U + date.Year, (unsigned)date.Month, (unsigned)date.Date,
           (unsigned)time.Hours, (unsigned)time.Minutes, (unsigned)time.Seconds);
  return result;
}

// 发送 TIME 2026/12/24 18:30:00 校时，TIME? 查询，行尾用 CR、LF 或 CRLF。
void TimeSync_Poll(void)
{
  // 没有完整命令，或者上一次回复还没发完，就先返回，让主循环继续处理传感器。
  if (read_pos == write_pos || tx != NULL)
    return;

  // 先复制整行，再释放队列中的位置。这样接收中断不会改写正在解析的命令。
  CommandLine line = lines[read_pos];
  read_pos = (read_pos + 1) % LINE_COUNT;

  const char *reply;
  if (strcmp(line.text, "TIME?") == 0)
    reply = QueryClock();
  else
    reply = SetClock(line.text) ? "OK\r\n" : "ERR\r\n";

  tx = reply;
  USART_ITConfig(USART1, USART_IT_TXE, ENABLE);
}
