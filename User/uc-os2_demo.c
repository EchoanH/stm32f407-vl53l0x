/**
 ****************************************************************************************************
 * @file        uc-os2_demo.c
 * @brief       激光测距系统的任务创建、数据共享和声光报警
 ****************************************************************************************************
 */

#include "./SYSTEM/sys/sys.h"
#include "./BSP/LED/led.h"
#include "./BSP/BEEP/beep.h"
#include "os.h"
#include "uc-os2_demo.h"
#include "demo.h"

/* 一、任务配置
 * uC/OS-II 的优先级数值越小，任务越先运行。
 * 优先级 1 留给互斥锁做优先级继承，不能再分配给普通任务。
 */
#define RANGE_MUTEX_PRIO        1
#define ALARM_TASK_PRIO         2       /* 报警任务，优先响应距离变化 */
#define CONTROL_TASK_PRIO       3       /* 控制任务，读取并处理测距数据 */
#define SHOW_TASK_PRIO          5       /* 显示任务，刷新 LCD */
#define START_TASK_PRIO         10      /* 启动任务，完成初始化后挂起 */

/* 堆栈大小以 OS_STK 为单位。本工程中每个 OS_STK 占 4 字节。 */
#define START_STK_SIZE          512
#define SHOW_STK_SIZE           768
#define CONTROL_STK_SIZE        1536    /* 传感器初始化调用层次较深，分配 6 KB */
#define ALARM_STK_SIZE          384

static OS_STK start_stack[START_STK_SIZE];
static OS_STK show_stack[SHOW_STK_SIZE];
static OS_STK control_stack[CONTROL_STK_SIZE];
static OS_STK alarm_stack[ALARM_STK_SIZE];

/* 二、任务间通信
 * 控制任务写入最新结果，显示任务取走一份副本，报警任务只看报警标志。
 */
#define FLAG_DISPLAY            0x01    /* 第 0 位：有新数据需要显示 */
#define FLAG_ALARM              0x02    /* 第 1 位：1 表示报警，0 表示解除 */

static OS_EVENT *range_mutex;           /* 保护下面的距离和状态文字 */
static OS_FLAG_GRP *range_flags;        /* 显示和报警共用一个事件标志组 */
static RangeReading latest;             /* 最近一次测距结果 */
static char *latest_state = "SAMPLING     ";

/**
 * @brief       检查操作系统函数的返回值
 * @param       error：uC/OS-II 返回的错误码
 * @retval      无
 */
static void check(INT8U error)
{
    if (error != OS_ERR_NONE)
    {
        /* 内核对象或任务操作失败，关闭蜂鸣器，点亮红灯提示故障。 */
        BEEP(0);
        LED0(0);
        while (1)
        {
        }
    }
}

/**
 * @brief       控制任务发布测距结果，通知报警任务和显示任务
 * @param       reading：测距结果；state：长期有效的状态字符串
 * @retval      无
 */
void publish_range(RangeReading reading, char *state)
{
    INT8U err;

    /* 距离和状态一起更新，避免 LCD 显示两次不同测量的数据。 */
    OSMutexPend(range_mutex, 0, &err);
    check(err);
    latest = reading;
    latest_state = state;               /* 只保存地址，调用处使用字符串常量 */
    err = OSMutexPost(range_mutex);
    check(err);

    /* 先处理报警，再通知 LCD 刷新。发送通知前已释放互斥锁。 */
    if (reading.alarm == 1)
    {
        OSFlagPost(range_flags, FLAG_ALARM, OS_FLAG_SET, &err);
    }
    else
    {
        OSFlagPost(range_flags, FLAG_ALARM, OS_FLAG_CLR, &err);
    }
    check(err);

    OSFlagPost(range_flags, FLAG_DISPLAY, OS_FLAG_SET, &err);
    check(err);
}

/**
 * @brief       显示任务，收到刷新通知后读取最新结果
 * @param       arg：任务参数，本任务未使用
 * @retval      无
 */
static void show_info(void *arg)
{
    INT8U err;
    RangeReading reading;
    char *state;

    (void)arg;
    display_init();                     /* 标题和阈值只画一次 */

    while (1)
    {
        /* 等待显示标志，收到后自动清除这一位，保留报警标志。 */
        OSFlagPend(range_flags, FLAG_DISPLAY, OS_FLAG_WAIT_SET_ANY | OS_FLAG_CONSUME, 0, &err);
        check(err);

        /* 只在复制数据时加锁，耗时的刷屏操作放在解锁后。 */
        OSMutexPend(range_mutex, 0, &err);
        check(err);
        reading = latest;
        state = latest_state;
        err = OSMutexPost(range_mutex);
        check(err);

        present(reading, state);
    }
}

/**
 * @brief       报警任务，控制 PF8 蜂鸣器和 PF9 红灯
 * @param       arg：任务参数，本任务未使用
 * @retval      无
 */
static void alarm_task(void *arg)
{
    INT8U err;

    (void)arg;
    while (1)
    {
        /* 没有报警时一直等待，不占用 CPU 轮询。 */
        OSFlagPend(range_flags, FLAG_ALARM, OS_FLAG_WAIT_SET_ANY, 0, &err);
        check(err);
        BEEP(1);                        /* 蜂鸣器高电平响 */
        LED0(0);                        /* 红灯低电平亮 */

        while (1)
        {
            /* 每次最多等待 200 ms。收到解除信号时立即退出，不必等满 200 ms。 */
            OSFlagPend(range_flags, FLAG_ALARM, OS_FLAG_WAIT_CLR_ALL, OS_TICKS_PER_SEC / 5U, &err);
            if (err == OS_ERR_NONE)
            {
                break;                  /* 控制任务已清除报警标志 */
            }
            if (err == OS_ERR_TIMEOUT)
            {
                LED0_TOGGLE();          /* 等待超时说明仍在报警，翻转红灯 */
            }
            else
            {
                check(err);             /* 其他错误交给内核错误处理函数 */
            }
        }

        BEEP(0);
        LED0(1);
    }
}

/**
 * @brief       启动任务，初始化系统节拍，创建互斥锁、事件标志组和三个应用任务
 * @param       arg：任务参数，本任务未使用
 * @retval      无
 */
static void start_task(void *arg)
{
    INT8U err;
    INT32U counts;

    (void)arg;
    counts = HAL_RCC_GetSysClockFreq() / OS_TICKS_PER_SEC;
    OS_CPU_SysTickInit(counts);          /* 1000 个节拍每秒，即 1 ms 一个节拍 */
    OSStatInit();                       /* 初始化 CPU 使用率统计 */

    range_mutex = OSMutexCreate(RANGE_MUTEX_PRIO, &err);
    check(err);
    range_flags = OSFlagCreate(0, &err); /* 初始时所有标志位均为 0 */
    check(err);

    /* 创建期间锁定调度，防止高优先级任务提前运行。
     * 堆栈从高地址向低地址增长，最后一个元素为初始栈顶。
     * 任务 ID 与优先级取相同数值。各任务均开启堆栈检查、清零和浮点上下文保存。
     */
    OSSchedLock();

    err = OSTaskCreateExt(show_info, 0, &show_stack[SHOW_STK_SIZE - 1],
                          SHOW_TASK_PRIO, SHOW_TASK_PRIO,
                          show_stack, SHOW_STK_SIZE, 0,
                          OS_TASK_OPT_STK_CHK | OS_TASK_OPT_STK_CLR | OS_TASK_OPT_SAVE_FP);
    check(err);

    err = OSTaskCreateExt(control_task, 0, &control_stack[CONTROL_STK_SIZE - 1],
                          CONTROL_TASK_PRIO, CONTROL_TASK_PRIO,
                          control_stack, CONTROL_STK_SIZE, 0,
                          OS_TASK_OPT_STK_CHK | OS_TASK_OPT_STK_CLR | OS_TASK_OPT_SAVE_FP);
    check(err);

    err = OSTaskCreateExt(alarm_task, 0, &alarm_stack[ALARM_STK_SIZE - 1],
                          ALARM_TASK_PRIO, ALARM_TASK_PRIO,
                          alarm_stack, ALARM_STK_SIZE, 0,
                          OS_TASK_OPT_STK_CHK | OS_TASK_OPT_STK_CLR | OS_TASK_OPT_SAVE_FP);
    check(err);

    OSSchedUnlock();                    /* 允许系统按优先级调度任务 */
    OSTaskSuspend(START_TASK_PRIO);     /* 启动任务只执行一次，随后挂起 */
    while (1)
    {
    }
}

/**
 * @brief       操作系统入口，由 main 调用，先创建启动任务，再开始调度
 * @param       无
 * @retval      无
 */
void uc_os2_demo(void)
{
    INT8U err;

    OSInit();
    err = OSTaskCreateExt(start_task, 0, &start_stack[START_STK_SIZE - 1],
                          START_TASK_PRIO, START_TASK_PRIO,
                          start_stack, START_STK_SIZE, 0,
                          OS_TASK_OPT_STK_CHK | OS_TASK_OPT_STK_CLR | OS_TASK_OPT_SAVE_FP);
    check(err);

    OSStart();                          /* 正常启动后由操作系统接管 CPU */
    while (1)
    {
    }
}
