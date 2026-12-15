#ifndef RECENT_SORT_CORE_H
#define RECENT_SORT_CORE_H

#include <stddef.h>
#include <stdint.h>

#define RS_DEFAULT_COUNT 3U
#define RS_RECENT_SLOTS 10U
#define RS_MAX_PENDING (RS_RECENT_SLOTS + 1U)
#define RS_NO_ITEM UINT16_MAX

enum RsTargetPosition {
    RS_TARGET_ALPHA = 0,
    RS_TARGET_RECENT_1 = 1,
    RS_TARGET_RECENT_2 = 2,
    RS_TARGET_RECENT_3 = 3
};

typedef struct RsPendingChange {
    uint16_t item_index;
    uint8_t target_position;
    uint8_t reserved;
} RsPendingChange;

typedef struct RsRecentPlan {
    uint16_t recent[RS_RECENT_SLOTS];
    uint8_t change_count;
    uint8_t reserved[3];
    RsPendingChange changes[RS_MAX_PENDING];
} RsRecentPlan;

int rs_ascii_casecmp(const char *left, const char *right);
void rs_normalize_path(char *path);
uint32_t rs_crc32(const void *data, size_t size);
int rs_generation_is_newer(uint32_t candidate, uint32_t current);
uint64_t rs_tick_for_position(uint64_t anchor_tick, uint64_t step_tick,
                              uint8_t target_position, unsigned int count);
int rs_plan_recent_update(const uint16_t old_recent[RS_RECENT_SLOTS],
                          uint16_t launched_item, unsigned int count,
                          RsRecentPlan *plan);

#endif
