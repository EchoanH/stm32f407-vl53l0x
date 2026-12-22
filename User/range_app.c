#include "./app.h"
#include "./SYSTEM/sys/sys.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"
#include "./BSP/LED/led.h"
#include "./BSP/KEY/key.h"


#include "./BSP/ATK_MS53L0/atk_ms53l0.h"
#include "vl53l0x_i2c_platform.h"

#include "./BSP/LCD/lcd.h"
#include "./BSP/BEEP/beep.h"
#include <stdio.h>
#define LIMIT_MM 20U
#define CAL_MM 100U

static VL53L0X_Dev_t s_dev;
static const char *s_stage;

static VL53L0X_Error sensor_init(void)
{
    VL53L0X_Error status;
    uint16_t model_id = 0;
    uint8_t vhv, phase, aperture;
    uint32_t spad_count;

    /* Official Explorer F407 wiring: PB11 SCL, PB10 SDA, PC0 XSH. */
    atk_ms53l0_hw_init();
    VL53L0X_comms_initialise(0, 0);
    s_dev.I2cDevAddr = ATK_MS53L0_IIC_ADDR;

    s_stage = "read ID at 0x29";
    delay_ms(50);  /* Additional settling time after releasing XSH. */
    printf("MCU idle: SCL=%u SDA=%u XSH=%u\r\n",
           (unsigned)HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_11),
           (unsigned)HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_10),
           (unsigned)HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_0));
    status = VL53L0X_RdWord(&s_dev, VL53L0X_REG_IDENTIFICATION_MODEL_ID, &model_id);
    if (status != VL53L0X_ERROR_NONE) return status;
    printf("Model ID: 0x%04X\r\n", (unsigned)model_id);
    if (model_id != ATK_MS53L0_MODULE_ID)
    {
        s_stage = "unexpected model ID (expected 0xEEAA)";
        return VL53L0X_ERROR_INVALID_PARAMS;
    }

    s_stage = "DataInit";
    status = VL53L0X_DataInit(&s_dev);
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "StaticInit";
    status = VL53L0X_StaticInit(&s_dev);
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "reference calibration";
    status = VL53L0X_PerformRefCalibration(&s_dev, &vhv, &phase);
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "SPAD management";
    status = VL53L0X_PerformRefSpadManagement(&s_dev, &spad_count, &aperture);
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "single ranging mode";
    status = VL53L0X_SetDeviceMode(&s_dev, VL53L0X_DEVICEMODE_SINGLE_RANGING);
    if (status != VL53L0X_ERROR_NONE) return status;
    /* ST VL53L0X API 1.0.4 SingleRanging_High_Accuracy, UM2039 7.1.
     * Limit values use Q16.16. Sigma is independent of the alarm threshold. */
    s_stage = "enable sigma check";
    status = VL53L0X_SetLimitCheckEnable(&s_dev, VL53L0X_CHECKENABLE_SIGMA_FINAL_RANGE, 1);
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "enable signal check";
    status = VL53L0X_SetLimitCheckEnable(&s_dev, VL53L0X_CHECKENABLE_SIGNAL_RATE_FINAL_RANGE, 1);
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "signal limit";
    status = VL53L0X_SetLimitCheckValue(&s_dev, VL53L0X_CHECKENABLE_SIGNAL_RATE_FINAL_RANGE,
                                        (FixPoint1616_t)(65536U / 4U)); /* 0.25 MCPS */
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "sigma limit";
    status = VL53L0X_SetLimitCheckValue(&s_dev, VL53L0X_CHECKENABLE_SIGMA_FINAL_RANGE,
                                        (FixPoint1616_t)(18U << 16)); /* 18 mm */
    if (status != VL53L0X_ERROR_NONE) return status;
    s_stage = "measurement timing budget";
    return VL53L0X_SetMeasurementTimingBudgetMicroSeconds(&s_dev, 200000U);
}


/* 最近五个有效值取中位数。无效帧不参与排序，连续三次丢失后清空历史。 */
static uint16_t samples[5];
static uint32_t smooth_q8;
static uint8_t count, next_sample, missed, alarm, confirming;

static void reset_samples(void)
{
    count = next_sample = missed = alarm = confirming = 0;
}

static void sort_mm(const uint16_t *values, uint16_t *sorted, uint8_t n)
{
    uint8_t i, j;
    for (i = 0; i < n; i++)
    {
        j = i;
        while (j && sorted[j - 1] > values[i])
        {
            sorted[j] = sorted[j - 1];
            j--;
        }
        sorted[j] = values[i];
    }
}

static uint16_t filtered_mm(uint16_t raw)
{
    uint16_t sorted[5], median;
    uint32_t target;
    samples[next_sample] = raw;
    next_sample = (next_sample + 1U) % 5U;
    if (count < 5) count++;
    sort_mm(samples, sorted, count);
    median = sorted[count / 2];
    target = (uint32_t)median << 8;

    /* Keep fractional mm between frames. Never smooth across the alarm
     * threshold, on startup, or following a large step in the median. */
    if (count < 3 || median <= LIMIT_MM + 5U || smooth_q8 <= ((LIMIT_MM + 5U) << 8) ||
        target > smooth_q8 + (8U << 8) || smooth_q8 > target + (8U << 8))
        smooth_q8 = target;
    else
        smooth_q8 = (3U * smooth_q8 + target + 2U) / 4U;
    return (uint16_t)((smooth_q8 + 128U) >> 8);
}

/* 使用实验箱竖屏的实际宽高，距离和状态各占固定一行。 */
static void show_result(char *value, char *state, uint16_t color)
{
    uint16_t x = (lcddev.width - 216U) / 2U;
    uint16_t y = lcddev.height / 3U;
    lcd_show_string(x, y, 216, 32, 32, value, color);
    lcd_show_string(x, y + 54U, 216, 24, 24, state, color);
}

static void no_distance(char *message)
{
    BEEP(0);
    LED0(1);
    LED1(1);
    show_result("  --.- cm", message, BLUE);
}

static void update_range(uint8_t status, uint16_t raw)
{
    static uint32_t last_flash;
    uint16_t mm, color;
    char distance[32];
    uint8_t near;
    uint32_t now = HAL_GetTick();

    if (status != 0 || raw == 0)
    {
        confirming = 0;
        if (++missed >= 3)
        {
            reset_samples();
            no_distance("INVALID RANGE");
        }
        printf("RangeStatus=%u raw=%u mm alarm=%u LCD=0x%04X\r\n", status, raw, alarm, lcddev.id);
        return;
    }
    missed = 0;
    mm = filtered_mm(raw);
    /* 先收集至少三帧，单次尖峰不能启动报警。 */
    near = count >= 3 && mm < LIMIT_MM;
    /* 连续两次中位数过近才启动，滤掉孤立波动。 */
    if (near && (confirming || alarm))
    {
        if (!alarm || now - last_flash >= 200U)
        {
            if (!alarm) LED0(0);
            else LED0_TOGGLE();
            last_flash = now;
        }
        alarm = 1;
    }
    else
    {
        alarm = 0;
        LED0(1);
    }
    BEEP(alarm);
    LED1(0);

    confirming = near;
    color = alarm ? RED : BLACK;
    /* 最大 6553.5 cm，固定九字符，短数字不会留下旧值。 */
    sprintf(distance, "%4u.%u cm", (unsigned)mm / 10U, (unsigned)mm % 10U);
    show_result(distance, alarm ? "TOO CLOSE    " :
                (count < 3 || near ? "SAMPLING     " : "NORMAL       "), color);
    printf("raw=%u mm filtered=%u.%u cm alarm=%u LCD=0x%04X\r\n",
           raw, mm / 10U, mm % 10U, alarm, lcddev.id);
}


static uint8_t ready;

/* A reset also restores the sensor's factory settings. Reapply only a
 * verified absolute offset, never add it to the reported distance again. */
static uint8_t calibrated;
static int32_t offset_um;

static void calibration_line(char *text, uint16_t color)
{
    uint16_t x = (lcddev.width - 216U) / 2U;
    lcd_show_string(x, lcddev.height / 3U + 150U, 216, 16, 16, text, color);
}

/* Require a release after power-up and after each calibration. Ranging
 * continues during the hold, even when KEY0 is stuck low at startup. */
static uint8_t key_armed, holding;
static uint8_t calibration_requested(void)
{
    static uint32_t started;
    if (KEY0 != 0)
    {
        key_armed = 1;
        holding = 0;
    }
    else if (key_armed)
    {
        if (!holding)
        {
            holding = 1;
            started = HAL_GetTick();
        }
        else if (HAL_GetTick() - started >= 800U)
        {
            key_armed = holding = 0;
            return 1;
        }
    }
    return 0;
}

static uint8_t target_in_range(uint16_t tolerance)
{
    VL53L0X_RangingMeasurementData_t sample;
    uint16_t values[15], sorted[15], median;
    uint8_t i, n = 0, stable = 0;

    for (i = 0; i < 15; ++i)
    {
        if (VL53L0X_PerformSingleRangingMeasurement(&s_dev, &sample) != VL53L0X_ERROR_NONE)
            return 0;
        if (sample.RangeStatus == 0 && sample.RangeMilliMeter > 0)
            values[n++] = sample.RangeMilliMeter;
    }
    if (n < 12) return 0;
    sort_mm(values, sorted, n);
    median = sorted[n / 2];
    for (i = 0; i < n; ++i)
    {
        if (sorted[i] + 5U >= median && sorted[i] <= median + 5U)
            ++stable;
    }
    printf("CAL: valid=%u stable=%u median=%u mm\r\n", n, stable, median);
    return stable >= 12 && median >= CAL_MM - tolerance && median <= CAL_MM + tolerance;
}

static void calibrate_offset(void)
{
    int32_t candidate = 0;
    uint8_t rit = 0;
    VL53L0X_Error status;
    char line[40];

    reset_samples();
    no_distance("CALIBRATING  ");
    calibration_line("Hold target at 10 cm       ", BLUE);
    s_stage = "check target";
    if (!target_in_range(30)) goto failed;

    /* ST API 1.0.4 disables the range ignore threshold without restoring it. */
    s_stage = "offset calibration";
    status = VL53L0X_GetLimitCheckEnable(&s_dev, VL53L0X_CHECKENABLE_RANGE_IGNORE_THRESHOLD, &rit);
    if (status == VL53L0X_ERROR_NONE)
        status = VL53L0X_PerformOffsetCalibration(&s_dev, (FixPoint1616_t)CAL_MM << 16, &candidate);
    if (status == VL53L0X_ERROR_NONE)
        status = VL53L0X_SetLimitCheckEnable(&s_dev, VL53L0X_CHECKENABLE_RANGE_IGNORE_THRESHOLD, rit);
    if (status != VL53L0X_ERROR_NONE)
    {
        printf("Calibration error=%d\r\n", (int)status);
        goto failed;
    }

    s_stage = "verify offset";
    if (candidate < -40000 || candidate > 40000 || !target_in_range(3)) goto failed;
    offset_um = candidate;
    calibrated = 1;
    sprintf(line, "CAL OK %3ld mm              ", (long)(candidate / 1000));
    calibration_line(line, BLUE);
    printf("CAL OK: offset=%ld um\r\n", (long)offset_um);
    return;

failed:
    /* The API may have cleared the offset and left TCC disabled. Force a
     * full reset before accepting any samples or enabling the alarm. */
    ready = 0;
    calibration_line("CAL FAIL - retry at 10 cm  ", RED);
    printf("CAL FAIL: %s, candidate=%ld um\r\n", s_stage, (long)candidate);
}


void app_init(void)
{
    uint16_t x = (lcddev.width - 216U) / 2U;
    uint16_t y = lcddev.height / 3U;
    char limit[32];
    reset_samples();
    ready = 0;
    calibrated = 0;
    key_armed = holding = 0;
    beep_init();
    lcd_clear(WHITE);
    lcd_show_string(x, y - 84U, 216, 24, 24, "VL53L0X", BLUE);
    lcd_show_string(x, y - 32U, 216, 16, 16, "Distance", BLACK);
    sprintf(limit, "Alarm below %u.%u cm", LIMIT_MM / 10U, LIMIT_MM % 10U);
    lcd_show_string(x, y + 104U, 216, 16, 16, limit, BLACK);
    no_distance("SAMPLING     ");
    lcd_show_string(x, y + 128U, 216, 16, 16, "Hold KEY0: CAL at 10 cm", BLUE);
    printf("Range V7 LCD=0x%04X %ux%u\r\n", lcddev.id, lcddev.width, lcddev.height);
}

void app_task(void)
{
    VL53L0X_RangingMeasurementData_t result;
    VL53L0X_Error status;

    if (!ready)
    {
        status = sensor_init();
        if (status == VL53L0X_ERROR_NONE && calibrated)
        {
            s_stage = "restore offset";
            status = VL53L0X_SetOffsetCalibrationDataMicroMeter(&s_dev, offset_um);
        }
        if (status != VL53L0X_ERROR_NONE)
        {
            printf("FAIL: %s, error=%d\r\n", s_stage, (int)status);
            no_distance("CHECK I2C    ");
            delay_ms(500);
            return;
        }
        ready = 1;
        printf("Init OK LCD=0x%04X %ux%u High Accuracy 200 ms\r\n", lcddev.id, lcddev.width, lcddev.height);
    }
    if (calibration_requested())
    {
        calibrate_offset();
        no_distance("SAMPLING     ");
        return;
    }
    status = VL53L0X_PerformSingleRangingMeasurement(&s_dev, &result);
    if (status != VL53L0X_ERROR_NONE)
    {
        ready = 0;
        reset_samples();
        no_distance("READ ERROR   ");
        printf("FAIL: ranging error=%d\r\n", (int)status);
        delay_ms(500);
        return;
    }
    update_range(result.RangeStatus, result.RangeMilliMeter);
    delay_ms(15);
}
