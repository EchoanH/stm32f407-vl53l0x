/**
 ****************************************************************************************************
 * @file        demo.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2022-06-21
 * @brief       ATK-MS53L0模块连续测量测试实验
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

#include "demo.h"
#include "./BSP/ATK_MS53L0/atk_ms53l0.h"
#include "./BSP/LED/led.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"

#include "./BSP/BEEP/beep.h"
#include "./BSP/LCD/lcd.h"
#include "range_filter.h"
#include <stdio.h>

#define DEMO_DEV_IIC_ADDDR  (ATK_MS53L0_IIC_ADDR + 1)               /* IIC通讯地址 */
#define DEMO_DEVICE_MODE    VL53L0X_DEVICEMODE_CONTINUOUS_RANGING   /* 连续测量模式 */
#define DEMO_BUDGET_TIME 50000U
static VL53L0X_Dev_t demo_dev;
static uint16_t x, y;

static int start_sensor(void)
{
    VL53L0X_DEV dev = &demo_dev;
    uint16_t id = 0;
    uint8_t vhv, phase, aperture;
    uint32_t spads;
    atk_ms53l0_hw_init();
    VL53L0X_comms_initialise(0, 0);
    dev->I2cDevAddr = ATK_MS53L0_IIC_ADDR;
    if (VL53L0X_RdWord(dev, VL53L0X_REG_IDENTIFICATION_MODEL_ID, &id) ||
        id != ATK_MS53L0_MODULE_ID) return -1;
    if (VL53L0X_SetDeviceAddress(dev, DEMO_DEV_IIC_ADDDR << 1)) return -2;
    dev->I2cDevAddr = DEMO_DEV_IIC_ADDDR;

    /* Sensor reference setup only. No target-based offset calibration. */
    if (VL53L0X_DataInit(dev) || VL53L0X_StaticInit(dev) ||
        VL53L0X_PerformRefCalibration(dev, &vhv, &phase) ||
        VL53L0X_PerformRefSpadManagement(dev, &spads, &aperture)) return -3;
    if (VL53L0X_SetDeviceMode(dev, DEMO_DEVICE_MODE) ||
        VL53L0X_SetMeasurementTimingBudgetMicroSeconds(dev, DEMO_BUDGET_TIME)) return -4;
    return VL53L0X_StartMeasurement(dev);
}

static void present(RangeReading r, char *state)
{
    static uint32_t last_flash;
    static uint8_t active;
    uint32_t now = HAL_GetTick();
    uint16_t color = r.alarm ? RED : (r.valid ? BLACK : BLUE);
    char value[20] = "  --.- cm";

    BEEP(r.alarm);
    if (!r.alarm) LED0(1);
    else if (!active || now - last_flash >= 200U)
    {
        if (!active) LED0(0);
        else LED0_TOGGLE();
        last_flash = now;
    }
    active = r.alarm;
    if (r.mm)
        sprintf(value, "%4u.%u cm", r.mm / 10U, r.mm % 10U);
    lcd_show_string(x, y, 216, 32, 32, value, color);
    lcd_show_string(x, y + 54U, 216, 24, 24, state, color);
}

static void process_sample(uint8_t status, uint16_t raw)
{
    RangeReading r = range_update(status, raw);
    char *state = r.valid ? (r.alarm ? "TOO CLOSE    " : "NORMAL       ") :
                            (r.mm ? "HOLD         " : "INVALID RANGE");
    present(r, state);
    printf("RangeStatus=%u raw=%u mm filtered=%u mm valid=%u alarm=%u\r\n",
           (unsigned)status, (unsigned)raw, (unsigned)r.mm, (unsigned)r.valid, (unsigned)r.alarm);
}

static void run_continuous(void)
{
    VL53L0X_RangingMeasurementData_t data;
    uint32_t started = HAL_GetTick();
    uint8_t ready;
    while (1)
    {
        if (VL53L0X_GetMeasurementDataReady(&demo_dev, &ready)) return;
        if (!ready)
        {
            if (HAL_GetTick() - started >= 500U) return;
            delay_ms(1);
            continue;
        }
        if (VL53L0X_GetRangingMeasurementData(&demo_dev, &data) ||
            VL53L0X_ClearInterruptMask(&demo_dev, 0)) return;
        process_sample(data.RangeStatus, data.RangeMilliMeter);
        started = HAL_GetTick();
    }
}

void demo_run(void)
{
    RangeReading empty = {0};
    char limit[32];
    int err;
    beep_init();
    x = (lcddev.width - 216U) / 2U;
    y = lcddev.height / 3U;
    lcd_clear(WHITE);
    lcd_show_string(x, y - 84U, 216, 24, 24, "VL53L0X", BLUE);
    lcd_show_string(x, y - 32U, 216, 16, 16, "Distance", BLACK);
    sprintf(limit, "ON < %u.%u  OFF >= %u.%u cm", LIMIT_MM / 10U, LIMIT_MM % 10U,
            ALARM_RELEASE_MM / 10U, ALARM_RELEASE_MM % 10U);
    lcd_show_string(x, y + 104U, 216, 16, 16, limit, BLACK);
    printf("Continuous ranging %lu us\r\n", (unsigned long)DEMO_BUDGET_TIME);
    while (1)
    {
        range_reset();
        present(empty, "SAMPLING     ");
        err = start_sensor();
        if (!err) run_continuous();
        present(empty, err ? "CHECK I2C    " : "READ ERROR   ");
        printf("Sensor restart, init=%d\r\n", err);
        delay_ms(500);
    }
}
