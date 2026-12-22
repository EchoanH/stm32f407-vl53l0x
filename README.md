# STM32F407 · ATK-MS53L0 官方连续测量例程

当前工程用于检查串口原始距离。源码来自正点原子新资料的「ATK-MS53L0 模块连续测量测试实验 / 探索者 STM32F407 开发板」。参见 [原厂说明](readme.txt) 和 [测量循环](User/demo.c)。

## 构建与观察

1. 使用 Keil MDK 5、ARM Compiler 5.06 update 6（build 750）及 STM32F4xx_DFP 3.1.1，打开 [VL53L0X.uvprojx](Projects/MDK-ARM/VL53L0X.uvprojx)，选择 `ATK-MS53L0` 目标并 Rebuild。
2. 本版固件为 `Output/Official/VL53L0X.hex`。原厂工程使用 ARMCC 5.06 u7 和 DFP 2.16.0。本地工程保留 [4 KB 启动栈](User/startup_range.s)，原包的 1 KB 小于本次链接报告的 1240 字节已知最大栈深度。
3. 核对 SCL PB11、SDA PB10、XSH PC0。启动后 LCD 只显示实验标题。通过 USART1（115200、8N1）观察 `Distance: 100mm` 等输出。一直出现 `ATK-MS53L0 Detect Failed!` 时检查模块连接和跳线。
4. 官方连续模式只启动一次，单次测量预算 20 ms。官方连续定时例程另外设置 1000 ms 周期。两者都通过串口输出毫米值。原版未检查 RangeStatus，异常读数不能直接作为有效距离。

当前工程未编入 `User/range_app.c`。如需 LCD 动态距离、KEY0 偏移校准和 2 cm 报警，完整版本见 [V7 的 21ace8d](https://github.com/EchoanH/stm32f407-vl53l0x/tree/21ace8d)。本版只做了离线编译，尚未实机验证。
