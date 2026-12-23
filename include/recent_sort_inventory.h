#ifndef RECENT_SORT_INVENTORY_H
#define RECENT_SORT_INVENTORY_H

#include "recent_sort_state.h"

#include <stdint.h>

int rs_device_available(const char *device);
int rs_inventory_devices_available(const RsInventory *inventory);
int rs_scan_inventory(RsInventory *inventory);
int rs_scan_inventory_device(RsInventory *inventory, const char *device);
int rs_inventory_same_items(const RsInventory *left,
                            const RsInventory *right);
int rs_prepare_inventory(RsInventory *scanned,
                         const RsInventory *previous,
                         const RsRecentState *previous_recent,
                         RsRecentState *new_recent,
                         uint64_t step_tick);
int rs_find_inventory_item(const RsInventory *inventory, const char *path,
                           uint8_t expected_kind);
int rs_queue_launch(const RsInventory *inventory, RsRecentState *recent,
                    const char *path, uint8_t kind, unsigned int count);
int rs_repair_all_timestamps(const RsInventory *inventory,
                             const RsRecentState *recent,
                             uint64_t step_tick, unsigned int count);
int rs_return_targets_present(const RsInventory *inventory,
                              const RsRecentCategory *before, uint16_t launched);
int rs_repair_return_timestamps(const RsInventory *inventory,
                                const RsRecentState *recent,
                                const RsRecentCategory *before, uint16_t launched,
                                uint64_t step_tick, unsigned int count);
int rs_update_folders(const char *root, const char *device,
                      const RsInventory *inventory, int promoted_category,
                      uint64_t step, unsigned int count, void *scratch);
int rs_restore_original_timestamps(const RsInventory *inventory);

#endif
