#include "./SYSTEM/sys/sys.h"
#include "./BSP/LED/led.h"
#include "./BSP/BEEP/beep.h"
#include "os.h"
#include "uc-os2_demo.h"
#include "demo.h"

#define START_TASK_PRIO   10
#define SHOW_TASK_PRIO     5
#define CONTROL_TASK_PRIO  3
#define ALARM_TASK_PRIO    2
#define RANGE_MUTEX_PRIO   1
#define FLAG_DISPLAY       1U
#define FLAG_ALARM         2U

static OS_STK start_stack[512], show_stack[768], control_stack[1536], alarm_stack[384];
static OS_EVENT *range_mutex;
static OS_FLAG_GRP *range_flags;
static RangeReading latest;
static char *latest_state = "SAMPLING     ";

static void check(INT8U error)
{
    if (error == OS_ERR_NONE) return;
    BEEP(0);
    LED0(0);
    for (;;) {}
}

/* Only copy the snapshot under the mutex. Never hold it across LCD or I2C. */
void publish_range(RangeReading r, char *state)
{
    INT8U err;
    OSMutexPend(range_mutex, 0, &err);
    check(err);
    latest = r;
    latest_state = state;  /* All callers use string literals. */
    check(OSMutexPost(range_mutex));
    OSFlagPost(range_flags, FLAG_ALARM, r.alarm ? OS_FLAG_SET : OS_FLAG_CLR, &err);
    check(err);
    OSFlagPost(range_flags, FLAG_DISPLAY, OS_FLAG_SET, &err);
    check(err);
}

static void show_info(void *arg)
{
    INT8U err;
    RangeReading r;
    char *state;
    (void)arg;
    display_init();
    for (;;)
    {
        OSFlagPend(range_flags, FLAG_DISPLAY, OS_FLAG_WAIT_SET_ANY | OS_FLAG_CONSUME, 0, &err);
        check(err);
        OSMutexPend(range_mutex, 0, &err);
        check(err);
        r = latest;
        state = latest_state;
        check(OSMutexPost(range_mutex));
        present(r, state);
    }
}

static void alarm_task(void *arg)
{
    INT8U err;
    (void)arg;
    for (;;)
    {
        OSFlagPend(range_flags, FLAG_ALARM, OS_FLAG_WAIT_SET_ANY, 0, &err);
        check(err);
        BEEP(1);
        LED0(0);
        for (;;)
        {
            OSFlagPend(range_flags, FLAG_ALARM, OS_FLAG_WAIT_CLR_ALL, OS_TICKS_PER_SEC / 5U, &err);
            if (err == OS_ERR_NONE) break;
            if (err != OS_ERR_TIMEOUT) check(err);
            LED0_TOGGLE();
        }
        BEEP(0);
        LED0(1);
    }
}

#define CREATE_TASK(fn, stack, prio) \
    check(OSTaskCreateExt(fn, 0, &stack[sizeof(stack)/sizeof(OS_STK)-1], prio, prio, \
                         stack, sizeof(stack)/sizeof(OS_STK), 0, \
                         OS_TASK_OPT_STK_CHK | OS_TASK_OPT_STK_CLR | OS_TASK_OPT_SAVE_FP))

static void start_task(void *arg)
{
    INT8U err;
    (void)arg;
    OS_CPU_SysTickInit(HAL_RCC_GetSysClockFreq() / OS_TICKS_PER_SEC);
    OSStatInit();
    range_mutex = OSMutexCreate(RANGE_MUTEX_PRIO, &err);
    check(err);
    range_flags = OSFlagCreate(0, &err);
    check(err);
    OSSchedLock();
    CREATE_TASK(show_info, show_stack, SHOW_TASK_PRIO);
    CREATE_TASK(control_task, control_stack, CONTROL_TASK_PRIO);
    CREATE_TASK(alarm_task, alarm_stack, ALARM_TASK_PRIO);
    OSSchedUnlock();
    OSTaskSuspend(START_TASK_PRIO);
    for (;;) {}
}

void uc_os2_demo(void)
{
    OSInit();
    CREATE_TASK(start_task, start_stack, START_TASK_PRIO);
    OSStart();
    for (;;) {}
}
