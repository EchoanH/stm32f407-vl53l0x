/**
 ****************************************************************************************************
 * @file        ranging.h
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2022-06-21
 * @brief       ATK-MS53L0 连续测距、数据处理和 LCD 显示（基于正点原子例程改写）
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 实验平台:正点原子 探索者 F407开发板
 * 在线视频:www.yuanzige.com
 * 技术论坛:www.openedv.com
 * 公司网址:www.alientek.com
 * 购买地址:openedv.taobao.com
 *
 ****************************************************************************************************
 */

#ifndef RANGING_H
#define RANGING_H

#include "range_filter.h"

void control_task(void *arg);       /* 控制任务入口，负责测距和故障重试 */
void display_init(void);            /* 显示任务启动时绘制固定界面 */
void present(RangeReading reading, char *state);  /* 刷新距离和状态 */

#endif
