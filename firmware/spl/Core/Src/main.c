#include "main.h"
#include "i2c.h"
#include "rtc.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"
#include "app_data.h"
#include "aht20.h"
#include "mpu6050.h"
#include "oled.h"
#include "led.h"
#include "buzzer.h"
#include "key.h"
#include "flash_storage.h"
#include "alarm.h"

uint32_t last_tim2 = 0;   // TIM2，每 5 ms 通知读取 MPU6050
uint32_t last_tim3 = 0;   // TIM3，每 2000 ms 通知启动 AHT20 测量
uint32_t last_tim4 = 0;   // TIM4，每 200 ms 通知更新 OLED 画面

bool oled_pending = false;  // 是否还有画面需要发送

bool over_temp = false;  // 是否已经进入超温状态

bool collision_pending = false;  // 是否有碰撞记录等待保存

static uint32_t last_retry = 0;

/* 单个模块未接好时，通过串口报告故障，其他模块仍可继续初始化。 */
static void ReportInitError(const char *message)
{
  Serial_WriteInitMessage(message);
}

// 保存一条历史记录
static bool SaveHistory(RecordType type, int16_t value)
{
  HistoryRecord record = {0};

  ClockTime time;
  ClockDate date;

  // 保存记录类型和测量值
  record.type = type;
  record.value = value;

  // 如果已经完成串口校时，就获取当前日期和时间
  if (TimeSync_IsSynced() && RTC_ReadClock(&date, &time))
  {
    record.year = date.Year;
    record.month = date.Month;
    record.day = date.Date;
    record.hour = time.Hours;
    record.minute = time.Minutes;
    record.second = time.Seconds;
    record.time_valid = 1;
  }

  return Flash_SaveRecord(&record);
}

int main(void)
{
  // 启动文件先执行 SystemInit，8 MHz 外部晶振经 PLL 倍频到 72 MHz。
  SystemCoreClockUpdate();
  if (SystemCoreClock != 72000000U) Error_Handler();
  NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);
  if (SysTick_Config(SystemCoreClock / 1000U)) Error_Handler();

  Board_GPIO_Init();
  Bus_Init();
  Serial_Init();
  if (!RTC_ClockInit()) ReportInitError("RTC init failed\r\n");
  Timers_Init();

  // 先开启串口接收，其他模块初始化期间也能收到校时命令。
  if (!TimeSync_Init())
  {
    ReportInitError("USART1 RX init failed\r\n");
  }

  // GPIO 已由 Board_GPIO_Init 配置。先熄灭指示灯、关闭蜂鸣器，再读取按键初始状态。
  LED_Init();
  Buzzer_Init();
  Key_Init();

  // 初始化 Flash，恢复之前保存的设置和历史记录
  Flash_Init();

  // 读取温湿度报警阈值
  Flash_LoadSettings(&g_settings);

  // OLED 在首帧传完后才开启显示。先写入空白画面，限时防止总线忙时一直等待。
  DriverStatus oled_status = OLED_Init();
  if (oled_status == DRV_OK)
  {
    uint32_t start = Tick_Millis();
    do
    {
      oled_status = OLED_RefreshStep();
    } while (oled_status == DRV_BUSY && Tick_Millis() - start < 100U);
  }
  if (oled_status != DRV_OK)
  {
    ReportInitError("OLED init failed\r\n");
  }

  // 立即启动第一次温湿度测量。结果由主循环读取，后续每 2 秒由 TIM3 通知。
  if (AHT20_Init() != DRV_OK)
  {
    ReportInitError("AHT20 init failed\r\n");
  }
  else if (AHT20_Start() != DRV_OK)
  {
    ReportInitError("AHT20 start failed\r\n");
  }

  // MPU6050 初始化成功后就会向 FIFO 写入样本，放在其他模块之后启动。
  if (MPU6050_Init() != DRV_OK)
  {
    ReportInitError("MPU6050 init failed\r\n");
  }

  // 传感器和初始画面准备好后统一开始计时。
  Timers_Start();

  while (1)
  {
    TimeSync_Poll();  // 有完整命令时才处理，不等待串口输入

    //=======================AHT20 温湿度测量=======================
    if(g_tim3_ticks != last_tim3)  // 每 2000 ms 通知启动 AHT20 测量
    {
      last_tim3 = g_tim3_ticks;    // 更新上次处理的计数
      if (AHT20_Start() != DRV_OK)
        g_aht20_valid = false;
    }
    if(AHT20_IsMeasuring())        // 如果正在测量，就尝试读取数据
    {
      DriverStatus status = AHT20_Read(&g_aht20_data);
      if (status != DRV_BUSY)
      {
        g_aht20_valid = (status == DRV_OK);
        // 测量成功后，检查温湿度是否超过阈值，必要时保存历史记录。
        if (g_aht20_valid)
        {
          int temp = g_aht20_data.temperature_x10;

          // 报警阈值转换为与传感器相同的单位
          int limit = g_settings.temp_warning * 10;

          // 如果温度超过一级阈值
          if(temp >= limit && !over_temp)
          {
            over_temp = true;
            if(!SaveHistory(RECORD_TEMP, temp))
            {
              // 保存失败
              over_temp = false;  // 失败后下次超过阈值仍然可以再次保存
            }
          }
          if(temp <= limit - 20)
          {
            over_temp = false;
          }
        }
      }
    }

    // =======================MPU6050 加速度测量=======================
    if(g_tim2_ticks != last_tim2)  // 每 5 ms 通知读取 MPU6050
    {
      last_tim2 = g_tim2_ticks;    // 更新上次处理的计数
      MPU6050_Data samples[MPU6050_BATCH_MAX];
      int count = MPU6050_Read(samples, MPU6050_BATCH_MAX);
      if(count > 0)
      {
        g_mpu6050_valid = true;
        for(int i = 0; i < count; ++i)
        {
          g_mpu6050_data = samples[i]; // 依次更新加速度数据
          // 判断车辆行驶状态
          g_car_state = CarState_Update();
          // 判断是否发生疑似碰撞
          if (Collision_Detect() && !g_collision_alarm)
          {
            // 触发碰撞报警
            g_collision_alarm = true;

            Key_Init();  // 重新读取按键状态，避免误触发
            g_page = PAGE_CLASH;  // 切换到碰撞数据页面

            // 标记需要保存碰撞记录
            collision_pending = true;
          }
        }
      }
      else if(count < 0)
      {
        g_mpu6050_valid = false;
        g_car_state = CAR_NO_DATA;
      }
    }
    if (collision_pending && Tick_Millis() - last_retry >= 1000)
    {
      last_retry = Tick_Millis();

      if (SaveHistory(RECORD_COLLISION, 0))
      {
        collision_pending = false;
      }
    }

    // ======================OLED 显示刷新=======================
    if(g_tim4_ticks != last_tim4)  // 每 200 ms 通知更新 OLED 画面
    {
      last_tim4 = g_tim4_ticks;    // 更新上次处理的计数
      
      OLED_Refresh();              // OLED 刷新
      
      // 画面绘制完成，通知主循环开始发送
      oled_pending = true;
    }
    if (oled_pending)              // 分批发送 OLED 显示数据
    {
      DriverStatus status;

      status = OLED_RefreshStep();

      // DRV_BUSY 表示还需要继续刷新
      // 成功或发生通信错误时，本轮刷新结束
      if (status != DRV_BUSY)
      {
        oled_pending = false;
      }
    }


    // =====================按键扫描处理=======================
    KeyEvent key_event = Key_Scan();
    if(key_event != KEY_NONE)
    {
      if(g_page == PAGE_MAIN)                 // 主页面按键处理
      {
        if(key_event == KEY_SW201_SHORT)      // 温湿度阈值设置
        {
          edit_settings = g_settings;
          g_page = PAGE_AHT20_SETTINGS;
        }
        else if(key_event == KEY_SW202_SHORT) // 加速度总览
        {
          g_page = PAGE_MPU6050_DATA;
        }
        else if(key_event == KEY_SW201_LONG)  // 温湿度历史数据
        {
          g_page = PAGE_AHT20_Record;
        }
        else if(key_event == KEY_SW202_LONG)  // 碰撞历史数据
        {
          g_page = PAGE_CLASH_Record;
        }
      }
      else if(g_page == PAGE_AHT20_SETTINGS)  // 温湿度阈值设置页面按键处理
      {
        if(key_event == KEY_SW201_SHORT)      // 数值增加
        {
          if(g_setting_item == SET_TEMP_WARNING) // 增加一级阈值
          {
            if(edit_settings.temp_warning + 1 < edit_settings.temp_alarm)
            {
              edit_settings.temp_warning++;
            }
          }
          else if(g_setting_item == SET_TEMP_ALARM) // 增加二级阈值
          {
            if(edit_settings.temp_alarm + 1 <= 60)
            {
              edit_settings.temp_alarm++;
            }
          }
          else if(g_setting_item == SET_HUM_HIGH) // 增加湿度上限
          {
            if(edit_settings.hum_high + 1 <= 100)
            {
              edit_settings.hum_high++;
            }
          }
          else if(g_setting_item == SET_HUM_LOW) // 增加湿度下限
          {
            if(edit_settings.hum_low + 1 + HUM_MIN_GAP <= edit_settings.hum_high)
            {
              edit_settings.hum_low++;
            }
          }
        }
        else if(key_event == KEY_SW202_SHORT) // 数值减少
        {
          if(g_setting_item == SET_TEMP_WARNING) // 减少一级阈值
          {
            if(edit_settings.temp_warning > 0)
            {
              edit_settings.temp_warning--;
            }
          }
          else if(g_setting_item == SET_TEMP_ALARM) // 减少二级阈值
          {
            if(edit_settings.temp_alarm - 1 > edit_settings.temp_warning)
            {
              edit_settings.temp_alarm--;
            }
          }
          else if(g_setting_item == SET_HUM_HIGH) // 减少湿度上限
          {
            if(edit_settings.hum_high - 1 >= edit_settings.hum_low + HUM_MIN_GAP)
            {
              edit_settings.hum_high--;
            }
          }
          else if(g_setting_item == SET_HUM_LOW) // 减少湿度下限
          {
            if(edit_settings.hum_low > 0)
            {
              edit_settings.hum_low--;
            }
          }
        }
        else if(key_event == KEY_SW203_SHORT) // 切换选项
        {
          // 切换当前选中的阈值项
          g_setting_item = (SettingItem)((g_setting_item + 1) % SET_COUNT);
        }
        else if(key_event == KEY_SW203_LONG)  // 保存并返回主页面
        {
          // 保存当前设置
          if (Flash_SaveSettings(&edit_settings))
          {
            g_settings = edit_settings;  // 更新全局变量
            g_setting_item = SET_TEMP_WARNING;  // 重置当前选中项
            // 保存成功，返回主页面
            g_page = PAGE_MAIN;
          }
          else
          {
            // 保存失败，继续停留在设置页面
          }
        }
      }
      else if(g_page == PAGE_AHT20_Record)    // 温湿度历史数据数据页面按键处理
      {
        if(key_event == KEY_SW201_LONG)      // 清空记录
        {
          // 清除超温记录
          if (Flash_ClearRecord(RECORD_TEMP))
          {
            // 清除成功
          }
        }
        else if(key_event == KEY_SW203_LONG)  // 返回主页面
        {
          g_page = PAGE_MAIN;
        }
      }
      else if(g_page == PAGE_CLASH_Record)    // 碰撞历史数据页面按键处理
      {
        if(key_event == KEY_SW201_LONG)      // 清空记录
        {
          // 清除碰撞记录
          if (Flash_ClearRecord(RECORD_COLLISION))
          {
            // 清除成功
          }
        }
        else if(key_event == KEY_SW203_LONG)  // 返回主页面
        {
          g_page = PAGE_MAIN;
        }
      }
      else if(g_page == PAGE_CLASH)           // 碰撞检测页面按键处理
      {
        if(key_event == KEY_SW203_LONG)      // 解除警报
        {
          g_collision_alarm = false;
          g_page = PAGE_MAIN;
        }
      }
      else if(g_page == PAGE_MPU6050_DATA)      // 加速度总览页面按键处理
      {
        if(key_event == KEY_SW203_LONG)      // 返回主页面
        {
          g_page = PAGE_MAIN;
        }
      }
    }

    // =====================报警状态处理=======================
    Alarm_Update();  // 更新 LED 和蜂鸣器状态
  }
}

void Error_Handler(void)
{
  __disable_irq();
  while (1) {}
}
