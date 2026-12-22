#include "./app.h"
#include "./SYSTEM/sys/sys.h"
#include "./SYSTEM/usart/usart.h"
#include "./SYSTEM/delay/delay.h"
#include "./BSP/LED/led.h"


#include "./BSP/ATK_MS53L0/atk_ms53l0.h"
#include "vl53l0x_i2c_platform.h"

#include "./BSP/LCD/lcd.h"
#include "./BSP/BEEP/beep.h"
#include <stdio.h>
#define LIMIT_MM 20U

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
    s_stage = "measurement timing budget";
    return VL53L0X_SetMeasurementTimingBudgetMicroSeconds(&s_dev, 33000);
}


/* 最近五个有效值取中位数。无效帧不参与排序，连续三次丢失后清空历史。 */
static uint16_t samples[5];
static uint8_t count, next_sample, missed, alarm, confirming;

static void reset_samples(void)
{
    count = next_sample = missed = alarm = confirming = 0;
}

static uint16_t median_mm(uint16_t mm)
{
    uint16_t sorted[5];
    uint8_t i, j;
    samples[next_sample] = mm;
    next_sample = (next_sample + 1U) % 5U;
    if (count < 5) count++;
    for (i = 0; i < count; i++)
    {
        j = i;
        while (j && sorted[j - 1] > samples[i])
        {
            sorted[j] = sorted[j - 1];
            j--;
        }
        sorted[j] = samples[i];
    }
    return sorted[count / 2];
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
    mm = median_mm(raw);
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

void app_init(void)
{
    uint16_t x = (lcddev.width - 216U) / 2U;
    uint16_t y = lcddev.height / 3U;
    char limit[32];
    reset_samples();
    ready = 0;
    beep_init();
    lcd_clear(WHITE);
    lcd_show_string(x, y - 84U, 216, 24, 24, "VL53L0X", BLUE);
    lcd_show_string(x, y - 32U, 216, 16, 16, "Distance", BLACK);
    sprintf(limit, "Alarm below %u.%u cm", LIMIT_MM / 10U, LIMIT_MM % 10U);
    lcd_show_string(x, y + 104U, 216, 16, 16, limit, BLACK);
    no_distance("SAMPLING     ");
    printf("Range V4 LCD=0x%04X %ux%u\r\n", lcddev.id, lcddev.width, lcddev.height);
}

void app_task(void)
{
    VL53L0X_RangingMeasurementData_t result;
    VL53L0X_Error status;

    if (!ready)
    {
        status = sensor_init();
        if (status != VL53L0X_ERROR_NONE)
        {
            printf("FAIL: %s, error=%d\r\n", s_stage, (int)status);
            no_distance("CHECK I2C    ");
            delay_ms(500);
            return;
        }
        ready = 1;
        printf("Init OK LCD=0x%04X %ux%u\r\n", lcddev.id, lcddev.width, lcddev.height);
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
    delay_ms(60);
}
