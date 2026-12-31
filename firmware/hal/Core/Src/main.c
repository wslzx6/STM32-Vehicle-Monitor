/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "main.h"
#include "i2c.h"
#include "rtc.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

#include "app_data.h"
#include "aht20.h"
#include "mpu6050.h"
#include "oled.h"
#include "led.h"
#include "buzzer.h"
#include "key.h"
#include "flash_storage.h"
#include "alarm.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

uint32_t last_tim2 = 0;   // TIM2，每 5 ms 通知读取 MPU6050
uint32_t last_tim3 = 0;   // TIM3，每 2000 ms 通知启动 AHT20 测量
uint32_t last_tim4 = 0;   // TIM4，每 200 ms 通知更新 OLED 画面

bool oled_pending = false;  // 是否还有画面需要发送

bool over_temp = false;  // 是否已经进入超温状态

bool collision_pending = false;  // 是否有碰撞记录等待保存

static uint32_t last_retry = 0;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* 单个模块未接好时，通过串口报告故障，其他模块仍可继续初始化。 */
static void ReportInitError(const char *message)
{
  HAL_UART_Transmit(&huart1, (uint8_t *)message, (uint16_t)strlen(message), 20);
}

// 保存一条历史记录
static bool SaveHistory(RecordType type, int16_t value)
{
  HistoryRecord record = {0};

  RTC_TimeTypeDef time;
  RTC_DateTypeDef date;

  // 保存记录类型和测量值
  record.type = type;
  record.value = value;

  // 如果已经完成串口校时，就获取当前日期和时间
  if (TimeSync_IsSynced())
  {
      if (HAL_RTC_GetTime(&hrtc, &time, RTC_FORMAT_BIN) == HAL_OK)
      {
        date = hrtc.DateToUpdate;

        // 保存年月日
        record.year  = date.Year;
        record.month = date.Month;
        record.day   = date.Date;

        // 保存时分秒
        record.hour   = time.Hours;
        record.minute = time.Minutes;
        record.second = time.Seconds;

        // 标记当前时间有效
        record.time_valid = 1;
      }
    }

    // 将记录保存到 Flash
    return Flash_SaveRecord(&record);
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
  
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_I2C1_Init();
  MX_USART1_UART_Init();
  MX_RTC_Init();
  MX_TIM2_Init();
  MX_TIM3_Init();
  MX_TIM4_Init();
  MX_TIM1_Init();
  /* USER CODE BEGIN 2 */

  // 先开启串口接收，其他模块初始化期间也能收到校时命令。
  if (!TimeSync_Init())
  {
    ReportInitError("USART1 RX init failed\r\n");
  }

  // GPIO 已由 MX_GPIO_Init 配置。先熄灭指示灯、关闭蜂鸣器，再读取按键初始状态。
  LED_Init();
  Buzzer_Init();
  Key_Init();

  // 初始化 Flash，恢复之前保存的设置和历史记录
  Flash_Init();

  // 读取温湿度报警阈值
  Flash_LoadSettings(&g_settings);

  // OLED 在首帧传完后才开启显示。先写入空白画面，限时防止总线忙时一直等待。
  HAL_StatusTypeDef oled_status = OLED_Init();
  if (oled_status == HAL_OK)
  {
    uint32_t start = HAL_GetTick();
    do
    {
      oled_status = OLED_RefreshStep();
    } while (oled_status == HAL_BUSY && HAL_GetTick() - start < 100U);
  }
  if (oled_status != HAL_OK)
  {
    ReportInitError("OLED init failed\r\n");
  }

  // 立即启动第一次温湿度测量。结果由主循环读取，后续每 2 秒由 TIM3 通知。
  if (AHT20_Init() != HAL_OK)
  {
    ReportInitError("AHT20 init failed\r\n");
  }
  else if (AHT20_Start() != HAL_OK)
  {
    ReportInitError("AHT20 start failed\r\n");
  }

  // MPU6050 初始化成功后就会向 FIFO 写入样本，放在其他模块之后启动。
  if (MPU6050_Init() != HAL_OK)
  {
    ReportInitError("MPU6050 init failed\r\n");
  }

  // 启动周期中断。回调在 tim.c 中，只更新各自的计数器。
  if (HAL_TIM_Base_Start_IT(&htim1) != HAL_OK ||  // 200 ms，LED 闪烁计时
      HAL_TIM_Base_Start_IT(&htim2) != HAL_OK ||  // 5 ms，MPU6050
      HAL_TIM_Base_Start_IT(&htim3) != HAL_OK ||  // 2000 ms，AHT20
      HAL_TIM_Base_Start_IT(&htim4) != HAL_OK)    // 200 ms，OLED
  {
    Error_Handler();
  }

 /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    TimeSync_Poll();  // 有完整命令时才处理，不等待串口输入

    //=======================AHT20 温湿度测量=======================
    if(g_tim3_ticks != last_tim3)  // 每 2000 ms 通知启动 AHT20 测量
    {
      last_tim3 = g_tim3_ticks;    // 更新上次处理的计数
      if (AHT20_Start() != HAL_OK)
        g_aht20_valid = false;
    }
    if(AHT20_IsMeasuring())        // 如果正在测量，就尝试读取数据
    {
      HAL_StatusTypeDef status = AHT20_Read(&g_aht20_data);
      if (status != HAL_BUSY)
      {
        g_aht20_valid = (status == HAL_OK);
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
    if (collision_pending && HAL_GetTick() - last_retry >= 1000)
    {
      last_retry = HAL_GetTick();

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
      HAL_StatusTypeDef status;

      status = OLED_RefreshStep();

      // HAL_BUSY 表示还需要继续刷新
      // 成功或发生通信错误时，本轮刷新结束
      if (status != HAL_BUSY)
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
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE|RCC_OSCILLATORTYPE_LSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.LSEState = RCC_LSE_ON;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_RTC;
  PeriphClkInit.RTCClockSelection = RCC_RTCCLKSOURCE_LSE;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
