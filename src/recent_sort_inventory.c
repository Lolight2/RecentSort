#include "recent_sort_inventory.h"

#include <pspiofilemgr.h>
#include <psprtc.h>

#include <stdio.h>
#include <string.h>

#define RS_UNCATEGORIZED "__uncategorized__"
#define RS_CHSTAT_CTIME 0x08
#define RS_CHSTAT_MTIME 0x20

static int g_scan_failed;

static int path_join2(char *out, size_t size, const char *left,
                      const char *right) {
    int length = snprintf(out, size, "%s/%s", left, right);
    return length >= 0 && (size_t)length < size ? 0 : -1;
}

static int starts_with_cat(const char *name) {
    return name != NULL &&
           (name[0] == 'C' || name[0] == 'c') &&
           (name[1] == 'A' || name[1] == 'a') &&
           (name[2] == 'T' || name[2] == 't') && name[3] == '_';
}

static const char *last_component(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

static void item_label(const RsItemRecord *item, char out[RS_PATH_MAX]) {
    const char *component = last_component(item->path);
    size_t length;
    snprintf(out, RS_PATH_MAX, "%s", component);
    if (item->kind != RS_ITEM_ISO) {
        return;
    }
    length = strlen(out);
    while (length > 0) {
        if (out[length - 1] == '.') {
            out[length - 1] = 0;
            break;
        }
        --length;
    }
}

static int supported_iso_name(const char *name) {
    const char *dot = strrchr(name, '.');
    if (dot == NULL) {
        return 0;
    }
    return rs_ascii_casecmp(dot, ".iso") == 0 ||
           rs_ascii_casecmp(dot, ".cso") == 0 ||
           rs_ascii_casecmp(dot, ".zso") == 0 ||
           rs_ascii_casecmp(dot, ".jso") == 0 ||
           rs_ascii_casecmp(dot, ".dax") == 0;
}

static int eboot_directory(const char *path) {
    static const char *names[] = {
        "EBOOT.PBP", "VBOOT.PBP", "FBOOT.PBP", "PBOOT.PBP", "PARAM.PBP"
    };
    unsigned int i;
    char file_path[RS_PATH_MAX];
    SceIoStat stat;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (path_join2(file_path, sizeof(file_path), path, names[i]) < 0) {
            g_scan_failed = 1;
            return 0;
        }
        memset(&stat, 0, sizeof(stat));
        int status = sceIoGetstat(file_path, &stat);
        if (status < 0 && (uint32_t)status != 0x80010002U) {
            g_scan_failed = 1;
            return 0;
        }
        if (status >= 0 && !FIO_S_ISDIR(stat.st_mode)) {
            return 1;
        }
    }
    return 0;
}

int rs_device_available(const char *device) {
    char root[8];
    SceUID fd;
    snprintf(root, sizeof(root), "%s/", device);
    fd = sceIoDopen(root);
    if (fd < 0) {
        return 0;
    }
    sceIoDclose(fd);
    return 1;
}

static SceUID open_optional_directory(const char *path) {
    SceIoStat stat;
    SceUID fd;
    memset(&stat, 0, sizeof(stat));
    int status = sceIoGetstat(path, &stat);
    if (status < 0) {
        if ((uint32_t)status != 0x80010002U) g_scan_failed = 1;
        return -1;
    }
    if (!FIO_S_ISDIR(stat.st_mode)) {
        g_scan_failed = 1;
        return -1;
    }
    fd = sceIoDopen(path);
    if (fd < 0) {
        g_scan_failed = 1;
    }
    return fd;
}

int rs_inventory_devices_available(const RsInventory *inventory) {
    unsigned int category;
    unsigned int item;
    for (category = 0; category < inventory->category_count; ++category) {
        unsigned int earlier;
        int already_checked = 0;
        for (earlier = 0; earlier < category; ++earlier) {
            if (rs_ascii_casecmp(inventory->categories[earlier].device,
                                 inventory->categories[category].device) == 0) {
                already_checked = 1;
                break;
            }
        }
        if (!already_checked &&
            !rs_device_available(inventory->categories[category].device)) {
            return 0;
        }
    }
    for (item = 0; item < inventory->item_count; ++item) {
        const RsItemRecord *current = &inventory->items[item];
        const RsCategoryRecord *owner =
            &inventory->categories[current->category_index];
        unsigned int earlier;
        int already_checked = 0;
        char root[RS_PATH_MAX];
        SceUID fd;
        for (earlier = 0; earlier < item; ++earlier) {
            const RsItemRecord *prior = &inventory->items[earlier];
            const RsCategoryRecord *prior_owner =
                &inventory->categories[prior->category_index];
            if (prior->kind == current->kind &&
                rs_ascii_casecmp(prior_owner->device, owner->device) == 0) {
                already_checked = 1;
                break;
            }
        }
        if (already_checked) {
            continue;
        }
        snprintf(root, sizeof(root), current->kind == RS_ITEM_ISO ?
                 "%s/ISO" : "%s/PSP/GAME", owner->device);
        fd = sceIoDopen(root);
        if (fd < 0) {
            return 0;
        }
        sceIoDclose(fd);
    }
    return 1;
}

static int find_category(const RsInventory *inventory, const char *device,
                         const char *name) {
    unsigned int i;
    for (i = 0; i < inventory->category_count; ++i) {
        if (rs_ascii_casecmp(inventory->categories[i].device, device) == 0 &&
            rs_ascii_casecmp(inventory->categories[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int add_category(RsInventory *inventory, const char *device,
                        const char *name) {
    int found = find_category(inventory, device, name);
    RsCategoryRecord *category;
    if (found >= 0) {
        return found;
    }
    if (strlen(device) >= RS_DEVICE_MAX || strlen(name) >= RS_CATEGORY_MAX ||
        inventory->category_count >= RS_MAX_CATEGORIES) {
        g_scan_failed = 1;
        return -1;
    }
    category = &inventory->categories[inventory->category_count];
    memset(category, 0, sizeof(*category));
    snprintf(category->device, sizeof(category->device), "%s", device);
    snprintf(category->name, sizeof(category->name), "%s", name);
    rs_normalize_path(category->device);
    rs_normalize_path(category->name);
    return inventory->category_count++;
}

static int add_item(RsInventory *inventory, const char *device,
                    const char *category_name, const char *path,
                    uint8_t kind) {
    RsItemRecord *item;
    int category;
    char normalized[RS_PATH_MAX];
    unsigned int i;
    if (strlen(path) >= sizeof(normalized)) {
        g_scan_failed = 1;
        return -1;
    }
    snprintf(normalized, sizeof(normalized), "%s", path);
    rs_normalize_path(normalized);

    for (i = 0; i < inventory->item_count; ++i) {
        if (rs_ascii_casecmp(inventory->items[i].path, normalized) == 0) {
            g_scan_failed = 1;
            return -1;
        }
    }
    if (inventory->item_count >= RS_MAX_ITEMS) {
        g_scan_failed = 1;
        return -1;
    }
    category = add_category(inventory, device, category_name);
    if (category < 0) {
        return -2;
    }

    item = &inventory->items[inventory->item_count++];
    memset(item, 0, sizeof(*item));
    snprintf(item->path, sizeof(item->path), "%s", normalized);
    item->category_index = (uint16_t)category;
    item->kind = kind;
    return 0;
}

static void scan_iso_category(RsInventory *inventory, const char *device,
                              const char *category_name,
                              const char *directory) {
    SceUID fd = sceIoDopen(directory);
    SceIoDirent entry;
    if (fd < 0) {
        g_scan_failed = 1;
        return;
    }
    memset(&entry, 0, sizeof(entry));
    {
        int read_result;
        while ((read_result = sceIoDread(fd, &entry)) > 0) {
        if (!FIO_S_ISDIR(entry.d_stat.st_mode) &&
            supported_iso_name(entry.d_name)) {
            char path[RS_PATH_MAX];
            if (path_join2(path, sizeof(path), directory, entry.d_name) == 0) {
                add_item(inventory, device, category_name, path, RS_ITEM_ISO);
            } else {
                g_scan_failed = 1;
            }
        }
        memset(&entry, 0, sizeof(entry));
        }
        if (read_result < 0) {
            g_scan_failed = 1;
        }
    }
    sceIoDclose(fd);
}

static void scan_iso_root(RsInventory *inventory, const char *device) {
    char root[RS_PATH_MAX];
    SceUID fd;
    SceIoDirent entry;
    snprintf(root, sizeof(root), "%s/ISO", device);
    fd = open_optional_directory(root);
    if (fd < 0) {
        return;
    }
    memset(&entry, 0, sizeof(entry));
    {
        int read_result;
        while ((read_result = sceIoDread(fd, &entry)) > 0) {
        char path[RS_PATH_MAX];
        if (entry.d_name[0] == '.') {
            memset(&entry, 0, sizeof(entry));
            continue;
        }
        if (path_join2(path, sizeof(path), root, entry.d_name) == 0) {
            if (FIO_S_ISDIR(entry.d_stat.st_mode) &&
                starts_with_cat(entry.d_name)) {
                scan_iso_category(inventory, device, entry.d_name, path);
            } else if (!FIO_S_ISDIR(entry.d_stat.st_mode) &&
                       supported_iso_name(entry.d_name)) {
                add_item(inventory, device, RS_UNCATEGORIZED, path,
                         RS_ITEM_ISO);
            }
        } else {
            g_scan_failed = 1;
        }
        memset(&entry, 0, sizeof(entry));
        }
        if (read_result < 0) {
            g_scan_failed = 1;
        }
    }
    sceIoDclose(fd);
}

static void scan_game_category(RsInventory *inventory, const char *device,
                               const char *category_name,
                               const char *directory) {
    SceUID fd = sceIoDopen(directory);
    SceIoDirent entry;
    if (fd < 0) {
        g_scan_failed = 1;
        return;
    }
    memset(&entry, 0, sizeof(entry));
    {
        int read_result;
        while ((read_result = sceIoDread(fd, &entry)) > 0) {
        if (FIO_S_ISDIR(entry.d_stat.st_mode) && entry.d_name[0] != '.') {
            char path[RS_PATH_MAX];
            if (path_join2(path, sizeof(path), directory, entry.d_name) == 0 &&
                eboot_directory(path)) {
                add_item(inventory, device, category_name, path,
                         RS_ITEM_EBOOT_DIR);
            } else if (strlen(directory) + strlen(entry.d_name) + 2U >=
                       sizeof(path)) {
                g_scan_failed = 1;
            }
        }
        memset(&entry, 0, sizeof(entry));
        }
        if (read_result < 0) {
            g_scan_failed = 1;
        }
    }
    sceIoDclose(fd);
}

static void scan_game_root(RsInventory *inventory, const char *device) {
    char root[RS_PATH_MAX];
    SceUID fd;
    SceIoDirent entry;
    snprintf(root, sizeof(root), "%s/PSP/GAME", device);
    fd = open_optional_directory(root);
    if (fd < 0) {
        return;
    }
    memset(&entry, 0, sizeof(entry));
    {
        int read_result;
        while ((read_result = sceIoDread(fd, &entry)) > 0) {
        char path[RS_PATH_MAX];
        if (!FIO_S_ISDIR(entry.d_stat.st_mode) || entry.d_name[0] == '.') {
            memset(&entry, 0, sizeof(entry));
            continue;
        }
        if (path_join2(path, sizeof(path), root, entry.d_name) < 0) {
            g_scan_failed = 1;
            memset(&entry, 0, sizeof(entry));
            continue;
        }
        if (starts_with_cat(entry.d_name)) {
            scan_game_category(inventory, device, entry.d_name, path);
        } else if (eboot_directory(path)) {
            add_item(inventory, device, RS_UNCATEGORIZED, path,
                     RS_ITEM_EBOOT_DIR);
        }
        memset(&entry, 0, sizeof(entry));
        }
        if (read_result < 0) {
            g_scan_failed = 1;
        }
    }
    sceIoDclose(fd);
}

static int compare_category(const RsCategoryRecord *left,
                            const RsCategoryRecord *right) {
    int result = rs_ascii_casecmp(left->device, right->device);
    return result != 0 ? result : rs_ascii_casecmp(left->name, right->name);
}

static void sort_categories_and_remap(RsInventory *inventory) {
    RsCategoryRecord old_categories[RS_MAX_CATEGORIES];
    unsigned int i;
    memcpy(old_categories, inventory->categories,
           inventory->category_count * sizeof(RsCategoryRecord));
    for (i = 1; i < inventory->category_count; ++i) {
        RsCategoryRecord value = inventory->categories[i];
        unsigned int j = i;
        while (j > 0 && compare_category(&value,
                                         &inventory->categories[j - 1]) < 0) {
            inventory->categories[j] = inventory->categories[j - 1];
            --j;
        }
        inventory->categories[j] = value;
    }

    for (i = 0; i < inventory->item_count; ++i) {
        char device[RS_DEVICE_MAX];
        char name[RS_CATEGORY_MAX];
        RsItemRecord *item = &inventory->items[i];
        RsCategoryRecord *old_category =
            &old_categories[item->category_index];
        int category;
        snprintf(device, sizeof(device), "%s", old_category->device);
        snprintf(name, sizeof(name), "%s", old_category->name);
        category = find_category(inventory, device, name);
        if (category >= 0) {
            item->category_index = (uint16_t)category;
        }
    }
}

/* Categories are sorted before this function; compare by category and label. */
static int compare_item(const RsItemRecord *left, const RsItemRecord *right) {
    char left_label[RS_PATH_MAX];
    char right_label[RS_PATH_MAX];
    int result;
    if (left->category_index != right->category_index) {
        return left->category_index < right->category_index ? -1 : 1;
    }
    item_label(left, left_label);
    item_label(right, right_label);
    result = rs_ascii_casecmp(left_label, right_label);
    return result != 0 ? result : rs_ascii_casecmp(left->path, right->path);
}

static void sort_items(RsInventory *inventory) {
    unsigned int i;
    for (i = 1; i < inventory->item_count; ++i) {
        RsItemRecord value = inventory->items[i];
        unsigned int j = i;
        while (j > 0 && compare_item(&value, &inventory->items[j - 1]) < 0) {
            inventory->items[j] = inventory->items[j - 1];
            --j;
        }
        inventory->items[j] = value;
    }
}

static void scan_device(RsInventory *inventory, const char *device) {
    if (rs_device_available(device)) {
        scan_iso_root(inventory, device);
        scan_game_root(inventory, device);
    }
}

static int finish_scan(RsInventory *inventory) {
    sort_categories_and_remap(inventory);
    sort_items(inventory);
    return g_scan_failed ? -1 : 0;
}

int rs_scan_inventory(RsInventory *inventory) {
    g_scan_failed = 0;
    rs_inventory_clear(inventory);
    scan_device(inventory, "ef0:");
    scan_device(inventory, "ms0:");
    return finish_scan(inventory);
}

int rs_scan_inventory_device(RsInventory *inventory, const char *device) {
    g_scan_failed = 0;
    rs_inventory_clear(inventory);
    if (device == NULL ||
        (rs_ascii_casecmp(device, "ef0:") != 0 &&
         rs_ascii_casecmp(device, "ms0:") != 0)) {
        return -2;
    }
    if (!rs_device_available(device)) {
        return -3;
    }
    scan_iso_root(inventory, device);
    scan_game_root(inventory, device);
    return finish_scan(inventory);
}

int rs_inventory_same_items(const RsInventory *left,
                            const RsInventory *right) {
    unsigned int i;
    if (left->category_count != right->category_count ||
        left->item_count != right->item_count) {
        return 0;
    }
    for (i = 0; i < left->category_count; ++i) {
        if (compare_category(&left->categories[i], &right->categories[i]) != 0) {
            return 0;
        }
    }
    for (i = 0; i < left->item_count; ++i) {
        if (left->items[i].kind != right->items[i].kind ||
            left->items[i].category_index != right->items[i].category_index ||
            rs_ascii_casecmp(left->items[i].path, right->items[i].path) != 0) {
            return 0;
        }
    }
    return 1;
}

static int stat_has_private_identity(const SceIoStat *stat) {
    unsigned int i;
    for (i = 0; i < sizeof(stat->st_private) / sizeof(stat->st_private[0]);
         ++i) {
        if (stat->st_private[i] != 0) {
            return 1;
        }
    }
    return 0;
}

static int stat_tick(const SceIoStat *stat, uint8_t kind, uint64_t *tick) {
    const ScePspDateTime *date = kind == RS_ITEM_ISO ?
        &stat->sce_st_ctime : &stat->sce_st_mtime;
    return sceRtcGetTick(date, tick);
}

int rs_find_inventory_item(const RsInventory *inventory, const char *path,
                           uint8_t expected_kind) {
    char normalized[RS_PATH_MAX];
    unsigned int i;
    SceIoStat launched_stat;
    int private_match = -1;
    int metadata_match = -1;
    unsigned int private_matches = 0;
    unsigned int metadata_matches = 0;
    if (path == NULL || strlen(path) >= sizeof(normalized)) {
        return -1;
    }
    snprintf(normalized, sizeof(normalized), "%s", path);
    rs_normalize_path(normalized);
    for (i = 0; i < inventory->item_count; ++i) {
        if ((expected_kind == 0 || inventory->items[i].kind == expected_kind) &&
            rs_ascii_casecmp(inventory->items[i].path, normalized) == 0) {
            return (int)i;
        }
    }

    /*
     * PRO may report a FAT 8.3 launch alias (for example CASTLE~1.CSO)
     * instead of the long directory entry inventoried by VSH. Resolve by
     * filesystem identity, never by reconstructing an ASCII alias. This also
     * handles Japanese and other non-ASCII long names without transliteration.
     */
    if (!expected_kind) return -1; /* inventory ownership requires exact paths */
    memset(&launched_stat, 0, sizeof(launched_stat));
    if (sceIoGetstat(normalized, &launched_stat) < 0) {
        return -1;
    }
    for (i = 0; i < inventory->item_count; ++i) {
        const RsItemRecord *item = &inventory->items[i];
        SceIoStat candidate_stat;
        uint64_t launched_tick;
        uint64_t candidate_tick;
        if (strncmp(normalized, item->path, 4) != 0 ||
            (expected_kind != 0 && item->kind != expected_kind)) {
            continue;
        }
        memset(&candidate_stat, 0, sizeof(candidate_stat));
        if (sceIoGetstat(item->path, &candidate_stat) < 0 ||
            candidate_stat.st_size != launched_stat.st_size ||
            FIO_S_ISDIR(candidate_stat.st_mode) !=
                FIO_S_ISDIR(launched_stat.st_mode)) {
            continue;
        }
        if (stat_has_private_identity(&launched_stat) &&
            stat_has_private_identity(&candidate_stat) &&
            memcmp(launched_stat.st_private, candidate_stat.st_private,
                   sizeof(launched_stat.st_private)) == 0) {
            private_match = (int)i;
            ++private_matches;
        }
        if (stat_tick(&launched_stat, item->kind, &launched_tick) == 0 &&
            stat_tick(&candidate_stat, item->kind, &candidate_tick) == 0 &&
            launched_tick == candidate_tick) {
            metadata_match = (int)i;
            ++metadata_matches;
        }
    }
    if (private_matches == 1) {
        return private_match;
    }
    return metadata_matches == 1 ? metadata_match : -1;
}

int rs_queue_launch(const RsInventory *inventory, RsRecentState *recent,
                    const char *path, uint8_t kind, unsigned int count) {
    int item_index;
    uint16_t category_index;
    RsRecentCategory *category;
    RsRecentPlan plan;

    if (inventory == NULL || recent == NULL || path == NULL ||
        (kind != RS_ITEM_ISO && kind != RS_ITEM_EBOOT_DIR) ||
        recent->inventory_generation != inventory->generation ||
        recent->category_count != inventory->category_count) {
        return -1;
    }
    item_index = rs_find_inventory_item(inventory, path, kind);
    if (item_index < 0) {
        return -2;
    }
    category_index = inventory->items[item_index].category_index;
    if (category_index >= recent->category_count) {
        return -3;
    }
    category = &recent->categories[category_index];
    if (rs_plan_recent_update(category->recent, (uint16_t)item_index,
                              count, &plan) < 0) return -5;
    memcpy(category->recent, plan.recent, sizeof(category->recent));
    return (int)plan.change_count;
}

static int get_item_tick(const RsItemRecord *item, uint64_t *tick) {
    SceIoStat stat;
    ScePspDateTime *date;
    memset(&stat, 0, sizeof(stat));
    if (sceIoGetstat(item->path, &stat) < 0 ||
        !!FIO_S_ISDIR(stat.st_mode) != (item->kind == RS_ITEM_EBOOT_DIR)) {
        return -1;
    }
    date = item->kind == RS_ITEM_ISO ?
        &stat.sce_st_ctime : &stat.sce_st_mtime;
    return sceRtcGetTick(date, tick);
}

static int set_item_tick(const RsItemRecord *item, uint64_t tick) {
    SceIoStat stat;
    ScePspDateTime date;
    memset(&stat, 0, sizeof(stat));
    memset(&date, 0, sizeof(date));
    if (sceRtcSetTick(&date, &tick) < 0) {
        return -1;
    }
    if (item->kind == RS_ITEM_ISO) {
        stat.sce_st_ctime = date;
        return sceIoChstat(item->path, &stat, RS_CHSTAT_CTIME);
    }
    stat.sce_st_mtime = date;
    return sceIoChstat(item->path, &stat, RS_CHSTAT_MTIME);
}

static int previous_item_by_path(const RsInventory *previous,
                                 const char *path) {
    if (previous == NULL) {
        return -1;
    }
    return rs_find_inventory_item(previous, path, 0);
}

static int previous_category(const RsInventory *previous,
                             const RsCategoryRecord *category) {
    return previous == NULL ? -1 :
        find_category(previous, category->device, category->name);
}

static int new_item_for_old_recent(const RsInventory *scanned,
                                   const RsInventory *previous,
                                   uint16_t old_item) {
    if (old_item == RS_NO_ITEM || old_item >= previous->item_count) {
        return -1;
    }
    return rs_find_inventory_item(scanned, previous->items[old_item].path,
                                  previous->items[old_item].kind);
}

int rs_prepare_inventory(RsInventory *scanned,
                         const RsInventory *previous,
                         const RsRecentState *previous_recent,
                         RsRecentState *new_recent,
                         uint64_t step_tick) {
    uint64_t now_tick = 0;
    unsigned int category;
    unsigned int item;

    if (step_tick == 0 || sceRtcGetCurrentTick(&now_tick) < 0 ||
        now_tick == 0) {
        return -1;
    }
    now_tick -= now_tick % step_tick;
    scanned->generation = previous != NULL && previous->generation != 0 ?
        previous->generation + 1U : 1U;

    for (category = 0; category < scanned->category_count; ++category) {
        int old_category = previous_category(previous,
                                             &scanned->categories[category]);
        if (old_category >= 0) {
            scanned->categories[category].anchor_tick =
                previous->categories[old_category].anchor_tick;
        } else {
            scanned->categories[category].anchor_tick = now_tick;
        }
    }

    for (item = 0; item < scanned->item_count; ++item) {
        RsItemRecord *current = &scanned->items[item];
        int old_item = previous_item_by_path(previous, current->path);
        if (old_item >= 0 && previous->items[old_item].original_tick != 0) {
            current->original_tick = previous->items[old_item].original_tick;
        } else if (get_item_tick(current, &current->original_tick) < 0 ||
                   !current->original_tick) {
            return -2;
        }
    }

    for (category = 0; category < scanned->category_count; ++category) {
        unsigned int rank = 0;
        uint64_t anchor = scanned->categories[category].anchor_tick;
        for (item = 0; item < scanned->item_count; ++item) {
            if (scanned->items[item].category_index == category) {
                uint64_t offset = rank * step_tick;
                if (anchor <= offset) {
                    return -3;
                }
                scanned->items[item].alpha_tick = anchor - offset;
                ++rank;
            }
        }
    }

    rs_recent_clear(new_recent, scanned);
    if (previous != NULL && previous_recent != NULL &&
        previous_recent->inventory_generation == previous->generation) {
        for (category = 0; category < scanned->category_count; ++category) {
            int old_category = previous_category(previous,
                                                 &scanned->categories[category]);
            unsigned int slot;
            unsigned int next_slot = 0;
            if (old_category < 0 ||
                (unsigned int)old_category >= previous_recent->category_count) {
                continue;
            }
            for (slot = 0; slot < RS_RECENT_SLOTS; ++slot) {
                int mapped = new_item_for_old_recent(
                    scanned, previous,
                    previous_recent->categories[old_category].recent[slot]);
                if (mapped >= 0 && scanned->items[mapped].category_index == category &&
                    next_slot < RS_RECENT_SLOTS) {
                    new_recent->categories[category].recent[next_slot++] =
                        (uint16_t)mapped;
                }
            }
        }
    }
    new_recent->generation = previous_recent != NULL &&
                             previous_recent->generation != 0 ?
        previous_recent->generation + 1U : 1U;
    new_recent->inventory_generation = scanned->generation;
    return 0;
}

static uint64_t desired_tick(const RsInventory *inventory,
                             const RsRecentState *recent,
                             uint16_t item_index, uint64_t step_tick,
                             unsigned int count) {
    const RsItemRecord *item = &inventory->items[item_index];
    const RsRecentCategory *category =
        &recent->categories[item->category_index];
    unsigned int slot;
    for (slot = 0; slot < count; ++slot) {
        if (category->recent[slot] == item_index) {
            return rs_tick_for_position(
                inventory->categories[item->category_index].anchor_tick,
                step_tick, (uint8_t)(RS_TARGET_RECENT_1 + slot), count);
        }
    }
    return item->alpha_tick;
}

static int repair_item(const RsInventory *inventory, const RsRecentState *recent,
                       uint16_t index, uint64_t step, unsigned int count) {
    uint64_t current = 0;
    uint64_t wanted = desired_tick(inventory, recent, index, step, count);
    uint64_t delta;
    if (get_item_tick(&inventory->items[index], &current) < 0) return -1;
    /* FAT may round the legacy fractional anchors by up to two seconds.
     * Ten-second ranks stay distinct within this margin. */
    delta = current > wanted ? current - wanted : wanted - current;
    if (delta && delta >= step / 5U)
        return set_item_tick(&inventory->items[index], wanted);
    return 0;
}

/* A promotion affects the launch and the former queue, including the
 * displaced last slot. Check the actual paths before trusting the journal. */
int rs_return_targets_present(const RsInventory *inventory,
                              const RsRecentCategory *before, uint16_t launched) {
    unsigned int slot;
    if (launched >= inventory->item_count) return 0;
    for (slot = 0; slot <= RS_RECENT_SLOTS; ++slot) {
        uint16_t id = slot ? before->recent[slot - 1] : launched;
        uint64_t tick = 0;
        if (id == RS_NO_ITEM || (slot && id == launched)) continue;
        if (id >= inventory->item_count ||
            inventory->items[id].category_index != inventory->items[launched].category_index ||
            get_item_tick(&inventory->items[id], &tick) < 0 || !tick ||
            (inventory->items[id].kind == RS_ITEM_EBOOT_DIR &&
             !eboot_directory(inventory->items[id].path))) return 0;
    }
    return 1;
}

int rs_repair_return_timestamps(const RsInventory *inventory,
                                const RsRecentState *recent,
                                const RsRecentCategory *before, uint16_t launched,
                                uint64_t step_tick, unsigned int count) {
    unsigned int slot;
    if (!step_tick || count > RS_RECENT_SLOTS || launched >= inventory->item_count ||
        !rs_recent_matches(recent, inventory)) return -1;
    for (slot = 0; slot <= RS_RECENT_SLOTS; ++slot) {
        uint16_t id = slot ? before->recent[slot - 1] : launched;
        if (id == RS_NO_ITEM || (slot && id == launched)) continue;
        if (id >= inventory->item_count ||
            inventory->items[id].category_index != inventory->items[launched].category_index ||
            repair_item(inventory, recent, id, step_tick, count) < 0) return -1;
    }
    return 0;
}

int rs_repair_all_timestamps(const RsInventory *inventory,
                             const RsRecentState *recent,
                             uint64_t step_tick, unsigned int count) {
    unsigned int item;
    int failures = 0;
    if (count > RS_RECENT_SLOTS || !step_tick ||
        !rs_recent_matches(recent, inventory)) return -1;
    for (item = 0; item < inventory->item_count; ++item) {
        if (repair_item(inventory, recent, (uint16_t)item, step_tick, count) < 0)
            ++failures;
    }
    return failures == 0 ? 0 : -failures;
}

int rs_restore_original_timestamps(const RsInventory *inventory) {
    unsigned int item;
    int failures = 0;
    for (item = 0; item < inventory->item_count; ++item) {
        uint64_t current;
        const RsItemRecord *entry = &inventory->items[item];
        if (!entry->original_tick || get_item_tick(entry, &current) < 0 ||
            (current != entry->original_tick &&
             set_item_tick(entry, entry->original_tick) < 0)) {
            ++failures;
        }
    }
    return failures == 0 ? 0 : -failures;
}
