#include "range_filter.h"

#define MEDIAN_N 5U
#define MEAN_N 9U
#define STEP_MM 16U

static uint16_t samples[MEDIAN_N], medians[MEAN_N];
static uint8_t used, next, length, head, missed, confirming;
static uint32_t sum;
static RangeReading reading;

void range_reset(void)
{
    used = next = length = head = missed = confirming = 0;
    sum = 0;
    reading.mm = reading.valid = reading.alarm = 0;
}

static uint16_t median_of_recent(uint16_t raw)
{
    uint16_t sorted[MEDIAN_N];
    uint8_t i, j;
    samples[next] = raw;
    next = (next + 1U) % MEDIAN_N;
    if (used < MEDIAN_N) ++used;
    for (i = 0; i < used; ++i)
    {
        for (j = i; j && sorted[j - 1] > samples[i]; --j)
            sorted[j] = sorted[j - 1];
        sorted[j] = samples[i];
    }
    return sorted[used / 2U];
}

RangeReading range_update(uint8_t status, uint16_t raw)
{
    uint16_t median;
    if (status != 0 || raw == 0 || raw > 2000U)
    {
        reading.valid = confirming = 0;
        if (++missed >= 3U) range_reset();
        return reading;
    }

    missed = 0;
    reading.valid = 1;
    median = median_of_recent(raw);
    /* Follow a sustained step without dragging the old average along. */
    if (median >= reading.mm + STEP_MM || reading.mm >= median + STEP_MM)
    {
        sum = 0;
        length = head = 0;
    }
    if (length == MEAN_N) sum -= medians[head];
    else ++length;
    medians[head] = median;
    sum += median;
    head = (head + 1U) % MEAN_N;
    reading.mm = (uint16_t)((sum + length / 2U) / length);

    if (reading.alarm)
    {
        if (reading.mm >= ALARM_RELEASE_MM) reading.alarm = 0;
        confirming = 0;
    }
    else if (used == MEDIAN_N && reading.mm < LIMIT_MM)
    {
        /* A lagging average alone must not start a new alarm. */
        if (confirming && median < LIMIT_MM) reading.alarm = 1;
        confirming = median < LIMIT_MM;
    }
    else
        confirming = reading.alarm = 0;
    return reading;
}
