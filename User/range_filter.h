/**
 * @file        range_filter.h
 * @brief       测距结果、报警阈值和滤波函数声明
 */
#ifndef RANGE_FILTER_H
#define RANGE_FILTER_H

#include <stdint.h>

/* 两个阈值都用毫米表示，修改后 LCD 提示也会跟着更新。 */
#define LIMIT_MM           40U     /* 小于 4.0 cm，连续确认后报警 */
#define ALARM_RELEASE_MM   45U     /* 达到 4.5 cm，解除报警 */

/* 控制任务把三个值作为一组交给显示任务，避免读到不同时刻的数据。 */
typedef struct
{
    uint16_t mm;                   /* 滤波后的距离，0 表示没有可显示的距离 */
    uint8_t alarm;                 /* 1 表示正在报警，0 表示未报警 */
    uint8_t valid;                 /* 本帧是否有效。短暂丢帧时 mm 仍保留上次结果 */
} RangeReading;

void range_reset(void);            /* 清空历史数据和报警状态 */
RangeReading range_update(uint8_t status, uint16_t raw);  /* 处理一帧原始数据 */

#endif
