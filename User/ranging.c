/**
 ****************************************************************************************************
 * @file        ranging.c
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

#include "ranging.h"
#include "./BSP/ATK_MS53L0/atk_ms53l0.h"
#include "uc-os2_demo.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"

#include "os.h"
#include "./BSP/LCD/lcd.h"
#include "range_filter.h"
#include <stdio.h>

#define DEMO_DEV_IIC_ADDR   (ATK_MS53L0_IIC_ADDR + 1)             /* 默认地址 0x29，启动后改为 0x2A */
#define DEMO_DEVICE_MODE    VL53L0X_DEVICEMODE_CONTINUOUS_RANGING /* 连续测量 */
#define DEMO_BUDGET_TIME    50000U                                /* 单次测量预算 50000 us，即 50 ms */

static VL53L0X_Dev_t demo_dev;          /* 保存传感器地址和工作参数，由控制任务使用 */
static uint16_t x, y;                   /* LCD 距离显示区的左上角坐标，由显示任务使用 */

/**
 * @brief       复位模块并启动连续测量
 * @param       无
 * @retval      0 表示成功；非零时控制任务稍后重新初始化
 */
static int start_sensor(void)
{
    VL53L0X_DEV dev = &demo_dev;
    uint16_t id = 0;
    uint8_t vhv, phase;                 /* 参考校准结果 */
    uint8_t aperture;                   /* 参考接收单元的类型 */
    uint32_t spads;                     /* 参考接收单元的数量 */

    /* 1. 通过 PC0 复位模块，再初始化 PB11、PB10 两根 IIC 信号线。 */
    atk_ms53l0_hw_init();
    VL53L0X_comms_initialise(0, 0);
    dev->I2cDevAddr = ATK_MS53L0_IIC_ADDR;

    /* 2. 读取模块编号。通信失败或编号不是 0xEEAA 时停止配置。 */
    if (VL53L0X_RdWord(dev, VL53L0X_REG_IDENTIFICATION_MODEL_ID, &id) != 0)
    {
        return -1;
    }
    if (id != ATK_MS53L0_MODULE_ID)
    {
        return -1;
    }

    /* 3. 沿用官方例程的地址设置。写地址时左移一位，设备结构体保存 7 位地址。 */
    if (VL53L0X_SetDeviceAddress(dev, DEMO_DEV_IIC_ADDR << 1) != 0)
    {
        return -2;
    }
    dev->I2cDevAddr = DEMO_DEV_IIC_ADDR;

    /* 4. 初始化传感器内部参数。参考校准由模块自动完成，无需摆放校准板。 */
    if (VL53L0X_DataInit(dev) != 0)
    {
        return -3;
    }
    if (VL53L0X_StaticInit(dev) != 0)
    {
        return -3;
    }
    if (VL53L0X_PerformRefCalibration(dev, &vhv, &phase) != 0)
    {
        return -3;
    }
    if (VL53L0X_PerformRefSpadManagement(dev, &spads, &aperture) != 0)
    {
        return -3;
    }

    /* 5. 选择连续测量模式，设置每次测量的时间预算。只需启动一次。 */
    if (VL53L0X_SetDeviceMode(dev, DEMO_DEVICE_MODE) != 0)
    {
        return -4;
    }
    if (VL53L0X_SetMeasurementTimingBudgetMicroSeconds(dev, DEMO_BUDGET_TIME) != 0)
    {
        return -4;
    }
    return VL53L0X_StartMeasurement(dev);
}

/**
 * @brief       刷新 LCD 上的距离和状态两行文字
 * @param       reading：控制任务发布的测距结果；state：状态文字
 * @retval      无
 */
void present(RangeReading reading, char *state)
{
    uint16_t color;
    char value[20] = "  --.- cm";       /* 没有可显示的距离时保留占位符 */

    if (reading.alarm == 1)
    {
        color = RED;                    /* 报警优先显示红色 */
    }
    else if (reading.valid == 1)
    {
        color = BLACK;
    }
    else
    {
        color = BLUE;                   /* 等待采样、短暂丢帧或通信异常 */
    }

    /* 例如 123 mm 显示为 12.3 cm。整数部分固定占四位，空格覆盖旧数字。 */
    if (reading.mm != 0)
    {
        sprintf(value, "%4u.%u cm", reading.mm / 10U, reading.mm % 10U);
    }
    lcd_show_string(x, y, 216, 32, 32, value, color);
    lcd_show_string(x, y + 54U, 216, 24, 24, state, color);
}

/**
 * @brief       处理一帧数据，通知其他任务并通过串口输出
 * @param       status：测距状态；raw：传感器返回的毫米值
 * @retval      无
 */
static void process_sample(uint8_t status, uint16_t raw)
{
    RangeReading reading;
    char *state;

    reading = range_update(status, raw);

    /* 状态文字统一占 13 个字符，刷新时可以完全覆盖上一行内容。 */
    if (reading.valid == 0)
    {
        if (reading.mm != 0)
        {
            state = "HOLD         ";    /* 暂时保留上一次的距离 */
        }
        else
        {
            state = "INVALID RANGE";    /* 已无可用距离 */
        }
    }
    else if (reading.alarm == 1)
    {
        state = "TOO CLOSE    ";
    }
    else
    {
        state = "NORMAL       ";
    }

    publish_range(reading, state);

    /* 保留原串口格式，便于对照原始值、滤波值和报警状态。 */
    printf("RangeStatus=%u raw=%u mm filtered=%u mm valid=%u alarm=%u\r\n",
           (unsigned)status, (unsigned)raw, (unsigned)reading.mm,
           (unsigned)reading.valid, (unsigned)reading.alarm);
}

/**
 * @brief       循环等待传感器完成测量，通信失败或等待超时时返回控制任务
 * @param       无
 * @retval      无
 */
static void run_continuous(void)
{
    VL53L0X_RangingMeasurementData_t data;
    uint32_t started = HAL_GetTick();   /* 从开始等待本帧的时刻计时 */
    uint8_t ready;

    while (1)
    {
        if (VL53L0X_GetMeasurementDataReady(&demo_dev, &ready) != 0)
        {
            return;
        }

        if (ready == 0)
        {
            if (HAL_GetTick() - started >= 500U)
            {
                return;                 /* 等待超过半秒，重新初始化传感器 */
            }
            OSTimeDly(1);               /* 休眠一个节拍，让其他就绪任务运行 */
            continue;
        }

        /* 先取出本次结果，再清除传感器的数据就绪标志。 */
        if (VL53L0X_GetRangingMeasurementData(&demo_dev, &data) != 0)
        {
            return;
        }
        if (VL53L0X_ClearInterruptMask(&demo_dev, 0) != 0)
        {
            return;
        }

        process_sample(data.RangeStatus, data.RangeMilliMeter);
        started = HAL_GetTick();        /* 开始等待下一帧 */
    }
}

/**
 * @brief       绘制一次固定界面，报警阈值和判断程序共用同一组常量
 * @param       无
 * @retval      无
 */
void display_init(void)
{
    char limit[32];

    /* 显示区宽 216 像素，水平居中，距离行放在屏幕高度的三分之一处。 */
    x = (lcddev.width - 216U) / 2U;
    y = lcddev.height / 3U;
    lcd_clear(WHITE);
    lcd_show_string(x, y - 84U, 216, 24, 24, "VL53L0X", BLUE);
    lcd_show_string(x, y - 32U, 216, 16, 16, "Distance", BLACK);

    /* ON 表示触发距离，OFF 表示解除距离。 */
    sprintf(limit, "ON < %u.%u  OFF >= %u.%u cm", LIMIT_MM / 10U, LIMIT_MM % 10U,
            ALARM_RELEASE_MM / 10U, ALARM_RELEASE_MM % 10U);
    lcd_show_string(x, y + 104U, 216, 16, 16, limit, BLACK);
}

/**
 * @brief       测距控制任务，负责初始化、连续采样以及异常后的自动重试
 * @param       arg：任务参数，本任务未使用
 * @retval      无
 */
void control_task(void *arg)
{
    RangeReading empty = {0};           /* 不显示距离，关闭报警 */
    int err;

    (void)arg;
    printf("Continuous ranging %lu us\r\n", (unsigned long)DEMO_BUDGET_TIME);

    while (1)
    {
        range_reset();                  /* 重新启动时丢弃上一次的滤波记录 */
        publish_range(empty, "SAMPLING     ");
        err = start_sensor();

        if (err == 0)
        {
            run_continuous();           /* 正常测距时一直在此函数内循环 */
            publish_range(empty, "READ ERROR   ");
        }
        else
        {
            publish_range(empty, "CHECK I2C    ");
        }

        /* 初始化失败或读取异常时，提示故障，等待半秒后重试。 */
        printf("Sensor restart, init=%d\r\n", err);
        OSTimeDly(OS_TICKS_PER_SEC / 2U);
    }
}
