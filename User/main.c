/**
 ****************************************************************************************************
 * @file        main.c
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

#include "./SYSTEM/sys/sys.h"
#include "./SYSTEM/delay/delay.h"
#include "./SYSTEM/usart/usart.h"
#include "./BSP/LED/led.h"
#include "./BSP/LCD/lcd.h"
#include "uc-os2_demo.h"
#include "./BSP/BEEP/beep.h"

/**
 * @brief       程序入口，先初始化硬件，再启动 uC/OS-II
 * @param       无
 * @retval      正常运行时由操作系统调度任务，不返回
 */
int main(void)
{
    /* 1. 配置系统时钟。延时和串口的初始化都要用到时钟频率。 */
    HAL_Init();                         /* 初始化 HAL 库 */
    sys_stm32_clock_init(336, 8, 2, 7); /* 设置系统主频为 168 MHz */
    delay_init(168);                    /* 配置延时函数和系统节拍 */

    /* 2. 初始化板载外设。测距模块由控制任务单独初始化。 */
    usart_init(115200);                 /* 串口 1 输出原始距离和滤波结果 */
    led_init();                         /* PF9 红灯用于报警闪烁 */
    lcd_init();                         /* 识别 LCD 型号，获取屏幕宽度和高度 */
    beep_init();                        /* 初始化 PF8 蜂鸣器，默认关闭 */

    /* 3. 进入 uc-os2_demo.c，创建启动任务并开始调度。 */
    uc_os2_demo();
}
