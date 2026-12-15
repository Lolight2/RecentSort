#include "recent_sort_core.h"

static unsigned char ascii_lower(unsigned char value) {
    if (value >= 'A' && value <= 'Z') {
        return (unsigned char)(value + ('a' - 'A'));
    }
    return value;
}

int rs_ascii_casecmp(const char *left, const char *right) {
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;

    while (*a != 0 && *b != 0) {
        unsigned char ca = ascii_lower(*a);
        unsigned char cb = ascii_lower(*b);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
        ++a;
        ++b;
    }

    if (*a == *b) {
        return 0;
    }
    return *a == 0 ? -1 : 1;
}

void rs_normalize_path(char *path) {
    unsigned char *cursor = (unsigned char *)path;
    if (cursor == NULL) {
        return;
    }

    while (*cursor != 0) {
        if (*cursor == '\\') {
            *cursor = '/';
        } else {
            *cursor = ascii_lower(*cursor);
        }
        ++cursor;
    }

    while (cursor - (unsigned char *)path > 4 && cursor[-1] == '/') {
        cursor[-1] = 0;
        --cursor;
    }
}

uint32_t rs_crc32(const void *data, size_t size) {
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = UINT32_C(0xFFFFFFFF);
    size_t i;

    for (i = 0; i < size; ++i) {
        uint32_t value = bytes[i];
        unsigned int bit;
        crc ^= value;
        for (bit = 0; bit < 8; ++bit) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xEDB88320) & mask);
        }
    }
    return ~crc;
}

int rs_generation_is_newer(uint32_t candidate, uint32_t current) {
    return (int32_t)(candidate - current) > 0;
}

uint64_t rs_tick_for_position(uint64_t anchor_tick, uint64_t step_tick,
                              uint8_t target_position, unsigned int count) {
    if (target_position < RS_TARGET_RECENT_1 ||
        target_position > count || count > RS_RECENT_SLOTS) {
        return anchor_tick;
    }
    return anchor_tick +
           (uint64_t)(count + 1U - target_position) * step_tick;
}

static int contains_item(const uint16_t items[RS_RECENT_SLOTS], uint16_t item) {
    unsigned int i;
    for (i = 0; i < RS_RECENT_SLOTS; ++i) {
        if (items[i] == item) {
            return 1;
        }
    }
    return 0;
}

static void add_change(RsRecentPlan *plan, uint16_t item,
                       uint8_t target_position) {
    unsigned int i;
    if (item == RS_NO_ITEM) {
        return;
    }

    for (i = 0; i < plan->change_count; ++i) {
        if (plan->changes[i].item_index == item) {
            plan->changes[i].target_position = target_position;
            return;
        }
    }

    if (plan->change_count < RS_MAX_PENDING) {
        RsPendingChange *change = &plan->changes[plan->change_count++];
        change->item_index = item;
        change->target_position = target_position;
        change->reserved = 0;
    }
}

int rs_plan_recent_update(const uint16_t old_recent[RS_RECENT_SLOTS],
                          uint16_t launched_item, unsigned int count,
                          RsRecentPlan *plan) {
    unsigned int old_index;
    unsigned int new_count = 0;
    unsigned int slot;

    if (count > RS_RECENT_SLOTS || old_recent == NULL || plan == NULL || launched_item == RS_NO_ITEM) {
        return -1;
    }

    for (slot = 0; slot < sizeof(*plan); ++slot) {
        ((uint8_t *)plan)[slot] = 0;
    }
    for (slot = 0; slot < RS_RECENT_SLOTS; ++slot) {
        plan->recent[slot] = RS_NO_ITEM;
    }

    if (count != 0) plan->recent[new_count++] = launched_item;
    for (old_index = 0;
         old_index < RS_RECENT_SLOTS && new_count < count;
         ++old_index) {
        uint16_t item = old_recent[old_index];
        if (item != RS_NO_ITEM && item != launched_item &&
            !contains_item(plan->recent, item)) {
            plan->recent[new_count++] = item;
        }
    }

    for (slot = 0; slot < RS_RECENT_SLOTS; ++slot) {
        if (plan->recent[slot] != old_recent[slot]) {
            add_change(plan, plan->recent[slot],
                       (uint8_t)(RS_TARGET_RECENT_1 + slot));
        }
    }

    for (old_index = 0; old_index < RS_RECENT_SLOTS; ++old_index) {
        uint16_t item = old_recent[old_index];
        if (item != RS_NO_ITEM && !contains_item(plan->recent, item)) {
            add_change(plan, item, RS_TARGET_ALPHA);
        }
    }

    return 0;
}
