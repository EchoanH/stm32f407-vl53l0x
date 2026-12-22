#ifndef RANGE_FILTER_H
#define RANGE_FILTER_H
#include <stdint.h>

#define LIMIT_MM 40U
#define ALARM_RELEASE_MM 45U

typedef struct {
    uint16_t mm;  /* Zero means no displayable distance. */
    uint8_t alarm;
    uint8_t valid;  /* Current frame, independent of the held LCD value. */
} RangeReading;

void range_reset(void);
RangeReading range_update(uint8_t status, uint16_t raw);
#endif
