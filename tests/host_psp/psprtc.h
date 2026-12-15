#ifndef HOST_PSPRTC_H
#define HOST_PSPRTC_H

#include <stdint.h>

typedef struct ScePspDateTime {
    uint16_t year;
    uint16_t month;
    uint16_t day;
    uint16_t hour;
    uint16_t minute;
    uint16_t second;
    uint32_t microsecond;
} ScePspDateTime;

int sceRtcGetTick(const ScePspDateTime *date, uint64_t *tick);
int sceRtcSetTick(ScePspDateTime *date, const uint64_t *tick);
int sceRtcGetCurrentTick(uint64_t *tick);

#endif
