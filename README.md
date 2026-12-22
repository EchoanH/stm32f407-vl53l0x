# STM32F407 · VL53L0X 连续测距与近距离报警

基于正点原子探索者 F407 的 ATK-MS53L0 连续测量例程。上电后自动测距，LCD 以厘米显示一位小数。保留 ST 初始化所需的参考校准和 SPAD 管理，无需按键或放置校准板。

## 构建与接线

使用 Keil MDK 5、ARMCC 5.06 update 6 和 STM32F4xx_DFP 3.1.1。打开 [VL53L0X.uvprojx](Projects/MDK-ARM/VL53L0X.uvprojx)，选择 ATK-MS53L0 目标并 Rebuild。固件为 `Output/Range/VL53L0X.hex`。原始串口例程见提交 5629d30。

SCL 接 PB11，SDA 接 PB10，XSH 接 PC0。PF8 控制蜂鸣器，PF9 控制红灯。USART1 使用 115200、8N1，输出 RangeStatus、原始毫米值 raw、滤波毫米值 filtered、当前帧有效标志 valid 和报警标志 alarm。

## µC/OS-II 任务调度

[main.c](User/main.c) 初始化外设后进入 [uc_os2_demo](User/uc-os2_demo.c)。启动任务（优先级 10）完成 1 kHz 系统节拍、统计和同步对象初始化，创建三个应用任务后挂起。优先级数值越小越优先。

| 任务 | 优先级 | 工作方式 |
|---|---:|---|
| alarm_task | 2 | 等待报警标志。触发后打开蜂鸣器，每 200 ms 翻转红灯，报警标志清除时停止。 |
| control_task | 3 | 独占传感器和滤波器，等待新数据时休眠 1 tick。发布读数和报警状态，并通过串口输出。 |
| show_info | 5 | 等待显示事件，读取最新快照后更新 LCD。 |

互斥量只保护读数和状态文字，不跨越 I²C 通信或刷屏。事件标志组分别传递报警状态和显示刷新通知。PendSV 由系统移植层接管，SysTick 同时维护 HAL 与内核节拍。无按键任务、温湿度采集和手动校准。

## 测距与报警

- [ranging.c](User/ranging.c) 设置连续测量，单次预算 50 ms。通信异常或等待读数超时会关闭报警并重试初始化。
- [range_filter.c](User/range_filter.c) 只接收 RangeStatus 为 0 且在 1～2000 mm 的数据。前两帧无效时 LCD 标记 HOLD 并保留上次结果和报警状态，连续第三帧无效时清空历史、关闭报警并显示 INVALID RANGE。
- 最近五个有效值取中位数，再对最近九个中位数做四舍五入的滑动平均。中位数与上一输出相差至少 16 mm 时重置平均窗口。前几帧用已有样本填充。
- 收满五个有效值后，连续两次中位数和显示值均小于 40 mm 才启动蜂鸣器并闪烁红灯。有效显示值达到 45 mm 时解除。4.0～4.4 cm 保持原状态，减少临界点反复响停。目标进入盲区后，连续三帧无效仍会解除报警。
- 原 V7 的 range_app.c 未编入工程。原厂 readme.txt 只描述原始串口例程。

## 离线模拟

安装 Python、openpyxl 和 GCC。将 GCC 加入 PATH，在仓库根目录执行 `python tests/replay.py "距离测量数据.xlsx的实际路径"`。脚本编译实际滤波和显示报警函数，用模拟接口代替 LCD、LED、蜂鸣器和时钟，读取 Sheet1 第一列的 Distance 毫米记录。原始文件不随仓库分发。

原版只有 Distance 的记录按状态 0 输入。含 RangeStatus 的记录使用实测状态，并核对每行滤波值和有效标志。模拟覆盖 39/40 mm、44/45 mm 边界、异常尖峰、丢帧恢复、显示和报警任务的事件等待。主机模拟不运行真实内核调度器，需在开发板上复核节拍、响应及外设。
