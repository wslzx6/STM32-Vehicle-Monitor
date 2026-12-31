# STM32 车载环境与行驶状态监测系统

STM32F103C8T6 通过一条 I²C 总线读取 AHT20 和 MPU6050，在 OLED 上显示时间、温湿度与行驶状态。板载三色指示灯显示预警等级，疑似碰撞时蜂鸣器间歇鸣响。设置和两类历史记录保存在片内 Flash。

[实拍演示（静音，约 43 秒）](media/demo.mp4) · [操作指南](docs/guide.md) · [硬件工程](hardware/) · [测试记录](docs/testing.md)

<table>
<tr>
<td width="35%" align="center"><img src="media/board.jpg" width="310" alt="载板正面，含 STM32 最小系统板、OLED、指示灯、传感器、蜂鸣器和三个按键"></td>
<td valign="top">

### 读懂面板

| 指示灯 | 含义 |
| --- | --- |
| 🟢 绿灯常亮 | 正常监测 |
| 🔵 蓝灯常亮 | 一级温度预警或湿度越界 |
| 🔴 红灯常亮 | 二级温度报警 |
| 🔴 🔵 红蓝交替 | 疑似碰撞，长按 SW203 确认 |
| 蓝灯慢闪 | 传感器数据异常，检查接线 |

默认温度阈值为 **35 ℃ / 45 ℃**，湿度范围为 **30%～80% RH**。短按 SW201 可进入设置。

</td>
</tr>
</table>

> 本项目用于教学和模型车台架实验。运动状态和碰撞提示来自加速度阈值判断，未经实车安全验证。请勿用于事故认定、自动呼救或车辆控制。

## 选择固件

两版面向同一块载板，任选一版烧录。想复现实物测试可先用标准库版，想在 CubeMX 中调整外设可选 HAL 版。

| | 标准外设库 SPL | STM32Cube HAL |
| --- | --- | --- |
| 工程入口 | [Keil µVision 5](firmware/spl/VehicleMonitor2.uvprojx) | [CubeMX 配置](firmware/hal/VehicleMonitor2.ioc) · [CMake 工程](firmware/hal/CMakeLists.txt) |
| 构建指南 | [Keil + ARM Compiler 5](firmware/spl/README.md) | [CMake + Ninja + Arm GCC](firmware/hal/README.md) |
| 下载固件 | [标准库 HEX](firmware/spl/Objects/VehicleMonitor2.hex) | [HAL Release HEX](firmware/hal/hex/VehicleMonitor2.hex) |
| 主程序 | [main.c](firmware/spl/Core/Src/main.c) | [main.c](firmware/hal/Core/Src/main.c) |
| 按键采集 | [三个键全部轮询](firmware/spl/Core/Src/key.c) | [SW203 下降沿中断置位，主循环读取电平](firmware/hal/Core/Src/key.c) |

两版都由主循环做 20 ms 消抖，按住 1 秒触发一次长按。HAL 版的外部中断不会直接解除报警。

## 首次上电

1. 先按[引脚表](hardware/README.md)核对模块针序和供电。将板面水平放稳，MPU6050 的 +X 指向前方。
2. 通过 SWD 烧录所选 HEX。保留历史记录时，先备份并按扇区擦除。整片擦除会清空数据。
3. 上电静置约 1 秒。用 3.3 V 电平 USB 转串口模块交叉连接 PA9、PA10 并共地。以 115200、8N1 发送 `TIME 2026/12/26 10:30:00` 并附回车或换行，将示例替换为当前时间。收到 `OK` 后用 `TIME?` 核对。
4. 短按 SW202 查看加速度，长按 SW203 返回。主页长按 SW201 或 SW202 分别查看超温或碰撞记录。

## 程序结构

两版的 `Core/Src` 采用相同的模块划分。主循环读取计时标志并处理传感器、按键、显示和记录。中断中不等待 AHT20 转换。

| 文件 | 用途 |
| --- | --- |
| `mpu6050.c` | 读取 FIFO、静置校准、判断行驶状态和疑似碰撞 |
| `aht20.c`、`oled.c` | 分步测量温湿度、分批刷新 OLED |
| `key.c`、`alarm.c`、`led.c`、`buzzer.c` | 按键事件、报警优先级、指示灯和蜂鸣器控制 |
| `rtc.c`、`usart.c`、`flash_storage.c` | 串口校时、时钟和掉电存储 |
| `tim.c`、`app_data.c` | 定时器和共享状态 |

## 依赖与授权

项目保留了随工程使用的 STM32 外设驱动、CMSIS 和启动文件中的版权声明。HAL 依赖的许可文件见 [STM32F1 HAL](firmware/hal/Drivers/STM32F1xx_HAL_Driver/LICENSE.txt)、[CMSIS](firmware/hal/Drivers/CMSIS/LICENSE.txt) 和 [STM32F1 设备支持](firmware/hal/Drivers/CMSIS/Device/ST/STM32F1xx/LICENSE.txt)。本仓库没有另行为自编代码或硬件设计指定开源许可证。

