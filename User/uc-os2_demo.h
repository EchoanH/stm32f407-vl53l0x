/**
 * @file        uc-os2_demo.h
 * @brief       系统启动和任务间的数据传递
 */
#ifndef UC_OS2_DEMO_H
#define UC_OS2_DEMO_H

#include "range_filter.h"

void uc_os2_demo(void);             /* 初始化内核并启动任务调度 */

/* 由控制任务调用。状态文字使用字符串常量，供显示任务稍后读取。 */
void publish_range(RangeReading reading, char *state);

#endif
