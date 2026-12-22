/**
 ****************************************************************************************************
 * @file        range_filter.c
 * @brief       有效性检查、五点中值、九点滑动平均和报警判断
 * @note        本文件只由测距控制任务调用。距离统一用毫米，显示时才换算成厘米。
 ****************************************************************************************************
 */

#include "range_filter.h"

#define MEDIAN_N       5U       /* 最近 5 个有效距离取中位数，减小孤立跳变的影响 */
#define MEAN_N         9U       /* 最近 9 个中位数取平均，减小显示值的抖动 */
#define STEP_MM        16       /* 中位数与上次输出相差达到 16 mm 时，重新计算平均值 */

static uint16_t samples[MEDIAN_N];  /* 原始距离数组 */
static uint8_t sample_count;        /* 已存入的有效距离个数，最多 5 个 */
static uint8_t sample_index;        /* 下一次写入的位置 */

static uint16_t medians[MEAN_N];    /* 中位数数组 */
static uint8_t mean_count;          /* 参与平均的中位数个数，最多 9 个 */
static uint8_t mean_index;          /* 数组存满后，指向最早的中位数 */
static uint32_t sum;                /* 当前参与平均的中位数之和 */

static uint8_t missed;              /* 连续无效的次数 */
static uint8_t confirming;          /* 上一帧是否已满足报警条件 */
static RangeReading reading;        /* 保留上一帧结果，供下一帧判断使用 */

/**
 * @brief       清空平均值的计算记录，保留五点中值所需的数据
 * @param       无
 * @retval      无
 */
static void reset_mean(void)
{
    mean_count = 0;
    mean_index = 0;
    sum = 0;
}

/**
 * @brief       重新开始测距，清空滤波记录和报警状态
 * @param       无
 * @retval      无
 */
void range_reset(void)
{
    /* 计数清零后只读取新写入的数据，无需逐项清空数组。 */
    sample_count = 0;
    sample_index = 0;
    reset_mean();

    missed = 0;
    confirming = 0;
    reading.mm = 0;
    reading.valid = 0;
    reading.alarm = 0;
}

/**
 * @brief       将本次有效距离加入数组，排序后取中间值
 * @param       raw：本次原始距离，单位 mm
 * @retval      最近最多五次有效测量的中位数
 */
static uint16_t median_of_recent(uint16_t raw)
{
    uint16_t sorted[MEDIAN_N];
    uint16_t temp;
    uint8_t i;
    uint8_t j;

    /* 写到数组末尾后回到开头，下一次覆盖最早的数据。 */
    samples[sample_index] = raw;
    sample_index++;
    if (sample_index == MEDIAN_N)
    {
        sample_index = 0;
    }
    if (sample_count < MEDIAN_N)
    {
        sample_count++;
    }

    /* 在副本上排序，避免打乱原数组的覆盖顺序。 */
    for (i = 0; i < sample_count; i++)
    {
        sorted[i] = samples[i];
    }

    /* 冒泡排序：相邻两个数比较，把较大的数移到后面。 */
    for (i = 0; i < sample_count - 1; i++)
    {
        for (j = 0; j < sample_count - 1 - i; j++)
        {
            if (sorted[j] > sorted[j + 1])
            {
                temp = sorted[j];
                sorted[j] = sorted[j + 1];
                sorted[j + 1] = temp;
            }
        }
    }

    /* 刚启动时可能只有 2 个或 4 个数，沿用原程序取中间偏大的一个。 */
    return sorted[sample_count / 2];
}

/**
 * @brief       对中位数做滑动平均，目标明显移动时加快响应
 * @param       median：本次中位数，单位 mm
 * @retval      四舍五入后的平均距离，单位 mm
 */
static uint16_t average_distance(uint16_t median)
{
    int difference;

    /* 用有符号整数记录变化量，靠近时为负，远离时为正。 */
    difference = median - reading.mm;
    if (difference >= STEP_MM || difference <= -STEP_MM)
    {
        reset_mean();
    }

    if (mean_count == MEAN_N)
    {
        sum -= medians[mean_index];     /* 数组已满，先减去即将被覆盖的旧值 */
    }
    else
    {
        mean_count++;                   /* 未满时按实际个数计算平均值 */
    }

    medians[mean_index] = median;
    sum += median;
    mean_index++;
    if (mean_index == MEAN_N)
    {
        mean_index = 0;
    }

    /* 整数除法会舍去小数，先加上除数的一半即可四舍五入。 */
    return (uint16_t)((sum + mean_count / 2U) / mean_count);
}

/**
 * @brief       根据距离更新报警状态，避免临界点附近反复响停
 * @param       median：本次中位数，单位 mm
 * @retval      无
 */
static void update_alarm(uint16_t median)
{
    /* 已报警时只检查解除条件。显示 4.0 到 4.4 cm 时继续报警。 */
    if (reading.alarm == 1)
    {
        if (reading.mm >= ALARM_RELEASE_MM)
        {
            reading.alarm = 0;
        }
        confirming = 0;
        return;
    }

    /* 收满五个有效值后，中位数和显示值都要小于 4.0 cm。
     * 同时检查中位数，可避免目标已经移开但平均值尚未跟上时误响。
     */
    if (sample_count == MEDIAN_N && median < LIMIT_MM && reading.mm < LIMIT_MM)
    {
        if (confirming == 1)
        {
            reading.alarm = 1;          /* 连续两帧满足条件，启动报警 */
        }
        confirming = 1;
    }
    else
    {
        confirming = 0;                 /* 条件中断，下次重新确认 */
    }
}

/**
 * @brief       每收到一帧测距数据调用一次
 * @param       status：传感器测距状态，0 表示正常；raw：原始距离，单位 mm
 * @retval      本帧有效标志、显示距离和报警状态
 */
RangeReading range_update(uint8_t status, uint16_t raw)
{
    uint16_t median;

    /* 无效值不参与滤波。前两次保留原距离和报警状态，第三次清空。 */
    if (status != 0 || raw == 0 || raw > 2000U)
    {
        reading.valid = 0;
        confirming = 0;
        missed++;
        if (missed >= 3)
        {
            range_reset();
        }
        return reading;
    }

    missed = 0;
    reading.valid = 1;
    median = median_of_recent(raw);     /* 第一步：去除孤立尖峰 */
    reading.mm = average_distance(median); /* 第二步：平滑距离 */
    update_alarm(median);               /* 第三步：判断是否报警 */
    return reading;
}
