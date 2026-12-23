#ifndef RECENT_SORT_STATE_H
#define RECENT_SORT_STATE_H

#include "recent_sort_core.h"

#include <stdint.h>

#define RS_STATE_VERSION 1U
#define RS_MAX_ITEMS 512U
#define RS_MAX_CATEGORIES 64U
#define RS_PATH_MAX 256U
#define RS_CATEGORY_MAX 64U
#define RS_DEVICE_MAX 5U

#define RS_INVENTORY_MAGIC UINT32_C(0x56495352) /* RSIV */
#define RS_RECENT_MAGIC UINT32_C(0x43525352)    /* RSRC */
#define RS_LAUNCH_MAGIC UINT32_C(0x4E4C5352)    /* RSLN */

enum RsItemKind {
    RS_ITEM_ISO = 1,
    RS_ITEM_EBOOT_DIR = 2
};

typedef struct RsCategoryRecord {
    char device[RS_DEVICE_MAX];
    char name[RS_CATEGORY_MAX];
    uint64_t anchor_tick;
} RsCategoryRecord;

typedef struct RsItemRecord {
    char path[RS_PATH_MAX];
    uint64_t original_tick;
    uint64_t alpha_tick;
    uint16_t category_index;
    uint8_t kind;
    uint8_t reserved;
} RsItemRecord;

typedef struct RsInventory {
    uint32_t generation;
    uint16_t category_count;
    uint16_t item_count;
    RsCategoryRecord categories[RS_MAX_CATEGORIES];
    RsItemRecord items[RS_MAX_ITEMS];
} RsInventory;

typedef struct RsRecentCategory {
    uint16_t recent[RS_RECENT_SLOTS];
} RsRecentCategory;

typedef struct RsRecentState {
    uint32_t generation;
    uint32_t inventory_generation;
    uint16_t category_count;
    uint16_t reserved;
    RsRecentCategory categories[RS_MAX_CATEGORIES];
} RsRecentState;

typedef struct RsLaunchRecord {
    uint32_t generation;
    uint8_t pending;
    uint8_t kind;
    uint16_t reserved;
    char path[RS_PATH_MAX];
} RsLaunchRecord;

typedef struct RsOptions {
    unsigned int recent_count;
    int sort_folders;
    int fast_return;
} RsOptions;

int rs_path_status(const char *root, const char *name);
int rs_adopt_state(const char *source, const char *dest, int vsh);
int rs_read_options(const char *root, RsOptions *options);
int rs_inventory_owned(const RsInventory *inventory, const char *device);
int rs_recent_matches(const RsRecentState *recent, const RsInventory *inventory);
int rs_store_load_matching(const char *root, const RsInventory *inventory,
                           RsRecentState *recent);
void rs_restore_prior_queue(const char *root, const RsInventory *inventory,
                            const RsRecentState *current, uint16_t launched,
                            unsigned int keep, RsRecentCategory *before);
void rs_inventory_clear(RsInventory *inventory);
void rs_recent_clear(RsRecentState *recent, const RsInventory *inventory);
int rs_store_ensure_directory(const char *state_root);
int rs_store_load_inventory(const char *state_root, RsInventory *inventory);
int rs_store_write_inventory(const char *state_root,
                             const RsInventory *inventory);
int rs_store_load_recent(const char *state_root, RsRecentState *recent);
int rs_store_write_recent(const char *state_root,
                          const RsRecentState *recent);
void rs_launch_clear(RsLaunchRecord *launch);
int rs_store_load_launch(const char *state_root, RsLaunchRecord *launch);
int rs_store_write_launch(const char *state_root,
                          const RsLaunchRecord *launch);
int rs_store_consume_launch(const char *state_root,
                            const RsLaunchRecord *launch);

#endif
