#ifndef __APP_H
#define __APP_H

/** @brief 初始化实验应用层。 */
void app_init(void);

/** @brief 执行一轮按键、串口和 LED 状态更新。 */
void app_task(void);

#endif
