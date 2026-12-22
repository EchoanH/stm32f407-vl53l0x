# STM32F407 激光测距

在 DNF407-EB 实验箱上使用 ATK-MS53L0（VL53L0X）测距。LCD 以厘米显示一位小数，距离小于 2.0 cm 并通过滤波确认后蜂鸣器响、LED0 闪烁。

## 从源码构建

1. 安装 Keil MDK 5、ARM Compiler 5.06 update 6（build 750）和 STM32F4xx_DFP 设备包。工程指定包版本为 3.1.1。
2. 打开 [VL53L0X.uvprojx](Projects/MDK-ARM/VL53L0X.uvprojx)，选择沿用的目标名 `USART`。
3. 执行 Rebuild。固件生成在 `Output/Range/VL53L0X.hex`。编译无需连接开发板或复制外层资料。

## 开发入口

- [User/main.c](User/main.c) 初始化系统和 LCD，循环调用应用任务。
- [User/range_app.c](User/range_app.c) 管理测距、五帧中值滤波、LCD 显示和报警。阈值常量 `LIMIT_MM` 以毫米为单位。
- [User/startup_range.s](User/startup_range.s) 分配 4096 字节栈。更换启动文件时请核对链接报告中的栈用量。
- [Drivers/BSP](Drivers/BSP) 包含测距模块、LCD、蜂鸣器和 LED 驱动。

## 硬件与复测

模块接板载 ATK MODULE，SCL 为 PB11，SDA 为 PB10，XSH 为 PC0。蜂鸣器为 PF8，LED0 为 PF9。接线请对照实际板卡版本。

USART1 使用 115200、8N1。V5 启动时可对比 `Range V5` 和 `Init OK` 两行的 LCD ID 与宽高，再核对屏幕数值和串口 `filtered`。连续三次无效读数后应显示 `INVALID RANGE`。

## KEY0 偏移校准（V5）

1. 从传感器光学窗口量出 **10.0 cm**，把平整的白色纸板正对窗口，保持静止。
2. 按住 KEY0（PE4）直到出现 `CALIBRATING` 后松开。校准期间暂停报警，等结果出现再移开纸板。
3. `CAL OK -12 mm` 表示已写入 −12 mm 偏移（示例）。传感器直接输出修正后的毫米数，LCD 和报警共用滤波后的距离。
4. 如果出现 `CAL FAIL`，请检查纸板位置和稳定性后重试。程序会重新初始化传感器，恢复本次上电最近一次成功的偏移。若从未成功则使用默认设置。

校准值保存在 RAM，**断电或单片机复位后需重新校准**。仅传感器通信异常引发的自动重初始化会恢复本次保存值。程序不写 Flash。

校准前 7 次测量中至少 5 次有效且在 60～140 mm 内，才会调用 ST 的 50 次采样校准。只接受绝对值不超过 40 mm 的偏移，并要求复测 7 次中至少 5 次有效且在 90～110 mm 内。这些是软件筛查条件，无法判断纸板是否真的放在 100 mm 处。单点校准主要修正固定偏差，建议用直尺复核多个距离及 2 cm 报警边界。

## 协作

在本目录运行 Git。提交前检查变更并全量编译，说明是否经过实机验证。保留原厂源码的许可证和编码，部分文件为 GBK。构建产物、个人调试设置和课程资料不纳入仓库。
