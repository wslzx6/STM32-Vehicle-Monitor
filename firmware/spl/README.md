# VehicleMonitor2 标准外设库版

用 Keil µVision 5 打开同目录的 `VehicleMonitor2.uvprojx`，选择 `VehicleMonitor2`，执行 **Rebuild all target files**。主程序在 [Core/Src/main.c](Core/Src/main.c)。编译所需的启动文件、CMSIS 和标准外设库均随工程提供。

## 编译与下载

- 已用本机 Keil MDK 5.24、ARM Compiler 5.06 update 5（build 528）和 STM32F1xx_DFP 2.2.0 重编。目标为 STM32F103C8T6，使用 C99 和 STM32F10x 标准外设库 V3.5.0。
- 应用代码采用 UTF-8。OLED 字库按 UTF-8 识别汉字，保留工程中的 `--no_multibyte_chars` 编译选项，编辑源文件时也请保持 UTF-8。
- [Objects/VehicleMonitor2.hex](Objects/VehicleMonitor2.hex) 可供下载。重新编译会生成带调试信息的 Objects/VehicleMonitor2.axf。
- 接开发板时在 Keil 的 Debug 和 Utilities 页面选择实际使用的下载器及 SWD 接口。若需保留旧设置和历史记录，先备份数据，并使用 **Erase Sectors**。**Erase Full Chip** 会清除历史记录。
- 程序空间为 0x08000000 至 0x0800EFFF，IROM1 长度为 0xF000。0x0800F000 至 0x0800F7FF 用于阈值，0x0800F800 至 0x0800FFFF 用于历史。保留原有数据布局、校验和两页轮换方式。请保持 IROM1 长度，以免代码增长覆盖记录。

## 结构与接线

| Keil 分组 | 职责 |
| --- | --- |
| Application | main 主循环，app_data 共享变量，alarm 处理报警，flash_storage 保存设置和记录 |
| Devices | aht20、mpu6050、oled、led、key、buzzer 各用独立的 .c 和 .h 文件 |
| Board | gpio、i2c、rtc、usart、tim 和 stm32f10x_it，负责外设配置与中断 |
| CMSIS、StdPeriph | 中容量启动文件、系统时钟和本工程使用的标准外设库模块 |

| 硬件 | 引脚及配置 |
| --- | --- |
| 时钟 | 8 MHz 外部高速晶振，系统时钟 72 MHz。RTC 使用 32.768 kHz 外部低速晶振 |
| OLED、AHT20、MPU6050 | PB6 为 SCL，PB7 为 SDA，共用硬件 I²C1，400 kHz。总线需要上拉到 3.3 V |
| LED | PA0 红、PA1 蓝、PA2 绿，高电平点亮 |
| 按键 | PA3、PA4、PA5 对应 SW201、SW202、SW203，外部上拉，按下接地。三个按键都由主循环轮询，消抖 20 ms，长按 1 s |
| 有源蜂鸣器 | PA6 高电平有效，接载板原有驱动级 |
| USART1 | PA9 发、PA10 收，115200，8N1。用 3.3 V 串口模块，TX 与 RX 交叉连接并共地 |

主循环保留原有任务顺序。TIM1 每 200 ms 为报警计时，TIM2 每 5 ms 通知处理 MPU6050 FIFO，TIM3 每 2 s 启动 AHT20，TIM4 每 200 ms 重绘 OLED。SysTick 提供 1 ms 计时。中断负责计时与串口收发，三个按键使用主循环轮询。主循环负责读取传感器、刷新屏幕、按键处理和报警。

## 上板核对

1. 上电后将板面水平放稳约 1 秒，MPU6050 的 +X 指向车头。检查温湿度、车辆状态和指示灯。未校时应显示“未校时”。
2. 关闭占用串口的程序，在工程目录的 PowerShell 中运行 `./Sync-Time.ps1 COM3`，将 COM3 换成实际端口。也可通过串口发送 `TIME 2026/12/26 10:30:00`，最后加回车或换行。回复 `OK` 后用 `TIME?` 查询。每次重新上电都要校时。
3. 在主页短按 SW201 进入设置，SW201 增加、SW202 减少、短按 SW203 换项，长按 SW203 保存并返回。湿度上下限至少相差 5 个百分点。短按 SW202 进入小车加速度页，长按 SW203 返回。
4. 在主页长按 SW201 查看超温记录，长按 SW202 查看碰撞记录。每类最多 4 条。记录页长按 SW203 返回，长按 SW201 将直接清空当前类别。
5. 用台架模拟输入核对报警。疑似碰撞时红蓝灯交替闪烁、蜂鸣器间歇鸣叫，长按 SW203 约 1 秒解除。检查断电重启后设置和历史记录仍能读取。

## 验证范围

Keil 重编通过，HEX 中断向量、中文字符串及 Flash 范围已核对。电脑模拟测试覆盖了日期转换、串口命令、Flash 换页和恢复、AHT20 测量等待与校验、MPU6050 采样与碰撞、按键、六个显示页面、报警及 I²C 收发控制流程。实板调试已检查两路直流输出、串口校时、指示灯分级提示、碰撞报警确认与断电后的历史回查，详见[测试说明](../../docs/testing.md)。总线波形和时钟长期误差未作定量测量。

保存任一阈值变更时会重置全部温湿度回差标志。碰撞报警期间，温湿度仍采集，但回差标志暂停更新，确认报警后再按当前读数判断。
