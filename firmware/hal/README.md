# STM32Cube HAL 版本

本目录是独立工程。主控为 STM32F103C8T6，主频 72 MHz。配置文件为 [VehicleMonitor2.ioc](VehicleMonitor2.ioc)，主循环位于 [Core/Src/main.c](Core/Src/main.c)。工程已包含 HAL 驱动、CMSIS、启动文件和链接脚本，可以直接编译。

## 从源码构建

确保 `cmake`、`ninja`、`arm-none-eabi-gcc`、`arm-none-eabi-g++` 和 `arm-none-eabi-objcopy` 在 PATH 中。以下命令在本目录执行。预设使用 Ninja，要求 CMake 3.22 或以上。

```sh
cmake --preset Release
cmake --build --preset Release
arm-none-eabi-size build/Release/VehicleMonitor2.elf
arm-none-eabi-objcopy -O ihex build/Release/VehicleMonitor2.elf build/Release/VehicleMonitor2.hex
```

如需调试，将上述预设与输出路径的 `Release` 改为 `Debug`。发布时使用 GNU Tools for STM32 14.3.1 和 CMake 4.4.0。可直接使用[预编译的 Release 固件](hex/VehicleMonitor2.hex)。

## 配置与维护

- [CMakePresets.json](CMakePresets.json) 指定编译器工具链，手写的设备驱动和应用模块在 [CMakeLists.txt](CMakeLists.txt) 中列出。
- [STM32F103xx_FLASH.ld](STM32F103xx_FLASH.ld) 将程序区限制到 60 KB，末尾 4 KB 供 [flash_storage.c](Core/Src/flash_storage.c) 使用。整片擦除会同时删除设置和记录。
- 原配置使用 CubeMX 6.18.1。如需重新生成，先备份工程并核对差异，特别留意自定义代码、源文件列表和 Flash 区域。若 CubeMX 要求项目目录与工程同名，可将本目录复制为 `VehicleMonitor2` 再打开。
- SW203 接 PA5，下降沿置位标志。长短按由主循环的 [Key_Scan](Core/Src/key.c) 判断。其余两键由主循环轮询。
- 两种固件共用[引脚定义](../../hardware/README.md)和[按键操作](../../docs/guide.md)。Windows 下可在本目录运行 `.\Sync-Time.ps1 COM3` 校时，端口号按实际修改。

