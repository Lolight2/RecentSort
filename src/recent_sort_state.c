#include "recent_sort_inventory.h"

#include <pspiofilemgr.h>
#include <psprtc.h>

#include <stdio.h>
#include <string.h>

typedef struct __attribute__((packed)) RsDiskHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;
    uint32_t generation;
    uint32_t payload_size;
    uint32_t payload_crc;
    uint32_t related_generation;
    uint16_t category_count;
    uint16_t item_count;
} RsDiskHeader;

typedef struct __attribute__((packed)) RsLaunchPayload {
    uint8_t pending;
    uint8_t kind;
    uint16_t reserved;
    char path[RS_PATH_MAX];
} RsLaunchPayload;

#define RS_INVENTORY_PAYLOAD_MAX \
    (sizeof(RsCategoryRecord) * RS_MAX_CATEGORIES + \
     sizeof(RsItemRecord) * RS_MAX_ITEMS)
/* V1 committed records have 16 unused bytes when no timestamp operations
 * are pending. Keep the first three IDs and pending_count at their original
 * offsets. For extended histories only, encode extra IDs in that unused
 * space. Old readers see a normal committed top three. On load even old
 * interrupted plans are recovered by reconciling the durable target order. */
typedef struct RsDiskRecent {
    uint16_t first[3];
    uint8_t pending_count;
    uint8_t reserved;
    uint16_t extra[7];
    uint16_t extra_count; /* inside the legacy pending buffer, cleared on downgrade */
} RsDiskRecent;
_Static_assert(sizeof(RsDiskRecent) == 24 && RS_RECENT_SLOTS <= 10, "v1 recent layout");
#define RS_RECENT_PAYLOAD_MAX (sizeof(RsDiskRecent) * RS_MAX_CATEGORIES)
#define RS_CRC_CHUNK 512U

static void build_slot_path(char *out, size_t out_size, const char *root,
                            const char *base, unsigned int slot) {
    snprintf(out, out_size, "%s/%s.%u", root, base, slot);
}

static int read_fully(SceUID fd, void *buffer, unsigned int size) {
    unsigned char *cursor = (unsigned char *)buffer;
    unsigned int done = 0;
    while (done < size) {
        int read = sceIoRead(fd, cursor + done, size - done);
        if (read <= 0) {
            return -1;
        }
        done += (unsigned int)read;
    }
    return 0;
}

static int write_fully(SceUID fd, const void *buffer, unsigned int size) {
    const unsigned char *cursor = (const unsigned char *)buffer;
    unsigned int done = 0;
    while (done < size) {
        int written = sceIoWrite(fd, cursor + done, size - done);
        if (written <= 0) {
            return -1;
        }
        done += (unsigned int)written;
    }
    return 0;
}

static int terminated_string(const char *value, size_t capacity) {
    return memchr(value, 0, capacity) != NULL;
}

static int valid_device(const char *device) {
    return terminated_string(device, RS_DEVICE_MAX) &&
           (strcmp(device, "ef0:") == 0 || strcmp(device, "ms0:") == 0);
}

static int valid_component(const char *s) {
    return *s && strcmp(s, ".") && strcmp(s, "..") &&
           !strpbrk(s, "/\\:");
}

static int valid_item_path(const RsItemRecord *item, const RsCategoryRecord *owner) {
    const char *path = item->path + 4;
    const char *leaf;
    size_t n = strlen(owner->name);
    if (item->kind == RS_ITEM_ISO && !strncmp(path, "/iso/", 5)) path += 5;
    else if (item->kind == RS_ITEM_EBOOT_DIR && !strncmp(path, "/psp/game/", 10)) path += 10;
    else return 0;
    leaf = strrchr(path, '/');
    if (!leaf) return !strcmp(owner->name, "__uncategorized__") && valid_component(path);
    return !strncmp(owner->name, "cat_", 4) &&
           (size_t)(leaf - path) == n && !strncmp(path, owner->name, n) &&
           valid_component(leaf + 1);
}

int rs_inventory_owned(const RsInventory *inventory, const char *device) {
    unsigned int i;
    for (i = 0; i < inventory->category_count; ++i)
        if (strcmp(inventory->categories[i].device, device)) return 0;
    return 1;
}

static int valid_inventory(const RsInventory *inventory) {
    unsigned int category;
    unsigned int item;
    for (category = 0; category < inventory->category_count; ++category) {
        const RsCategoryRecord *current = &inventory->categories[category];
        if (!valid_device(current->device) ||
            !terminated_string(current->name, RS_CATEGORY_MAX) ||
            !valid_component(current->name) || current->anchor_tick == 0) {
            return 0;
        }
    }
    for (item = 0; item < inventory->item_count; ++item) {
        const RsItemRecord *current = &inventory->items[item];
        const RsCategoryRecord *owner;
        if (current->category_index >= inventory->category_count ||
            !terminated_string(current->path, RS_PATH_MAX) ||
            current->original_tick == 0 || current->alpha_tick == 0 ||
            strstr(current->path, "/../") != NULL) {
            return 0;
        }
        owner = &inventory->categories[current->category_index];
        if (strncmp(current->path, owner->device, 4) != 0) {
            return 0;
        }
        if (!valid_item_path(current, owner)) return 0;
    }
    return 1;
}

static int valid_recent(const RsRecentState *recent, const RsInventory *inventory) {
    unsigned int c, i, j;
    if (recent->category_count > RS_MAX_CATEGORIES) return 0;
    for (c = 0; c < recent->category_count; ++c) {
        const uint16_t *ids = recent->categories[c].recent;
        for (i = 0; i < RS_RECENT_SLOTS; ++i) {
            uint16_t id = ids[i];
            if (id == RS_NO_ITEM) continue;
            if (id >= RS_MAX_ITEMS || (i && ids[i - 1] == RS_NO_ITEM)) return 0;
            if (inventory && (id >= inventory->item_count ||
                inventory->items[id].category_index != c)) return 0;
            for (j = 0; j < i; ++j) if (ids[j] == id) return 0;
        }
    }
    return 1;
}

int rs_recent_matches(const RsRecentState *recent, const RsInventory *inventory) {
    return recent->inventory_generation == inventory->generation &&
        recent->category_count == inventory->category_count &&
        valid_recent(recent, inventory);
}

void rs_inventory_clear(RsInventory *inventory) {
    if (inventory != NULL) {
        memset(inventory, 0, sizeof(*inventory));
    }
}

void rs_recent_clear(RsRecentState *recent, const RsInventory *inventory) {
    unsigned int category;
    memset(recent, 0, sizeof(*recent));
    recent->generation = 1;
    recent->inventory_generation = inventory->generation;
    recent->category_count = inventory->category_count;
    for (category = 0; category < recent->category_count; ++category) {
        unsigned int slot;
        for (slot = 0; slot < RS_RECENT_SLOTS; ++slot) {
            recent->categories[category].recent[slot] = RS_NO_ITEM;
        }
    }
}

int rs_store_ensure_directory(const char *state_root) {
    SceIoStat stat;
    memset(&stat, 0, sizeof(stat));
    if (sceIoGetstat(state_root, &stat) >= 0) {
        return FIO_S_ISDIR(stat.st_mode) ? 0 : -1;
    }
    return sceIoMkdir(state_root, 0777) >= 0 ? 0 : -2;
}

/* 0 means definitely absent. A device or permission error is not an
 * invitation to fall back to another copy of a user's settings. */
int rs_path_status(const char *root, const char *name) {
    char path[96];
    SceIoStat st;
    int n = snprintf(path, sizeof(path), "%s/%s", root, name);
    if (n < 0 || (size_t)n >= sizeof(path)) return -1;
    n = sceIoGetstat(path, &st);
    if ((uint32_t)n == 0x80010002U) return 0;
    return n < 0 || FIO_S_ISDIR(st.st_mode) ? -1 : 1;
}

/* Exclusive, byte-preserving import. A retry may reuse an identical file,
 * but mismatched or truncated files are left untouched for recovery. */
static int import_record(const char *from, const char *to, int copy) {
    unsigned char data[512], check[512];
    SceUID src = sceIoOpen(from, PSP_O_RDONLY, 0);
    SceUID dst;
    int rc = -1;
    if (src < 0) return -1;
    dst = sceIoOpen(to, copy ? PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL :
                    PSP_O_RDONLY, 0777);
    if (dst >= 0) {
        unsigned int total = 0;
        for (;;) {
            int n = sceIoRead(src, data, sizeof(data));
            if (n < 0) break;
            if (!n) {
                if (copy || sceIoRead(dst, check, 1) == 0) rc = 0;
                break;
            }
            total += (unsigned int)n;
            if (total > sizeof(RsDiskHeader) + RS_INVENTORY_PAYLOAD_MAX) break;
            if (copy) {
                if (write_fully(dst, data, n) < 0) break;
            } else if (read_fully(dst, check, n) < 0 || memcmp(data, check, n)) break;
        }
        if (sceIoClose(dst) < 0) rc = -1;
    }
    if (sceIoClose(src) < 0) rc = -1;
    return rc;
}

/* Only a Go worker whose PRX and selected data folder are on different
 * volumes needs this. The receipt is written last. Old logs are historical,
 * not state. No INI is ever created, merged or copied by the plugin. */
int rs_adopt_state(const char *source, const char *dest, int vsh) {
    static const char *const files[] = {
        "DISABLE.TXT", "RESTORE.TXT", "STRICT_PAUSE_GUARD.TXT", "GAME_LOGGING.TXT",
        "inventory.0", "inventory.1", "recent.0", "recent.1",
        "launch.0", "launch.1", "folders.0", "folders.1"
    };
    static const char tag[] = "RecentSort-v1";
    char from[96], to[96], receipt[96];
    int status = rs_path_status(dest, "adopted.v1");
    SceUID fd;
    unsigned int i, missing = 0;
    if (status < 0) return -1;
    snprintf(receipt, sizeof(receipt), "%s/adopted.v1", dest);
    if (status) {
        char buf[sizeof(tag)];
        fd = sceIoOpen(receipt, PSP_O_RDONLY, 0);
        if (fd < 0) return -1;
        status = read_fully(fd, buf, sizeof(buf));
        if (!status && sceIoRead(fd, from, 1) != 0) status = -1;
        if (sceIoClose(fd) < 0 || status || memcmp(buf, tag, sizeof(buf))) return -1;
        return 0;
    }
    /* Preflight every existing destination before adding anything. Do
     * not perform a full inventory migration while starting a game. */
    for (i = 0; i < sizeof(files)/sizeof(files[0]); ++i) {
        int have = rs_path_status(source, files[i]);
        int exists = rs_path_status(dest, files[i]);
        if (have < 0 || exists < 0 || (exists && !have) || (have && !vsh))
            return -1;
        if (!have) continue;
        if (!exists) { missing |= 1U << i; continue; }
        snprintf(from, sizeof(from), "%s/%s", source, files[i]);
        snprintf(to, sizeof(to), "%s/%s", dest, files[i]);
        if (import_record(from, to, 0) < 0) return -1;
    }
    for (i = 0; i < sizeof(files)/sizeof(files[0]); ++i) {
        if (!(missing & (1U << i))) continue;
        snprintf(from, sizeof(from), "%s/%s", source, files[i]);
        snprintf(to, sizeof(to), "%s/%s", dest, files[i]);
        if (import_record(from, to, 1) < 0 || import_record(from, to, 0) < 0)
            return -1;
    }
    fd = sceIoOpen(receipt, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_EXCL, 0777);
    if (fd < 0) return -1;
    status = write_fully(fd, tag, sizeof(tag));
    return sceIoClose(fd) < 0 ? -1 : status;
}

static uint32_t crc32_update(uint32_t crc, const void *data, size_t size) {
    const uint8_t *bytes = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < size; ++i) {
        unsigned int bit;
        crc ^= bytes[i];
        for (bit = 0; bit < 8; ++bit) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1U);
            crc = (crc >> 1) ^ (UINT32_C(0xEDB88320) & mask);
        }
    }
    return crc;
}

static uint32_t crc32_parts(const void *first, unsigned int first_size,
                            const void *second, unsigned int second_size) {
    uint32_t crc = UINT32_C(0xFFFFFFFF);
    crc = crc32_update(crc, first, first_size);
    crc = crc32_update(crc, second, second_size);
    return ~crc;
}

static int read_header(SceUID fd, uint32_t magic, unsigned int max_payload,
                       RsDiskHeader *header) {
    if (read_fully(fd, header, sizeof(*header)) < 0) {
        return -1;
    }
    if (header->magic != magic ||
        header->version != RS_STATE_VERSION ||
        header->header_size != sizeof(*header) ||
        header->payload_size > max_payload) {
        return -2;
    }
    return 0;
}

static int probe_slot(const char *path, uint32_t magic,
                      unsigned int max_payload, RsDiskHeader *header) {
    unsigned char chunk[RS_CRC_CHUNK];
    uint32_t crc = UINT32_C(0xFFFFFFFF);
    unsigned int remaining;
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    int result = -1;
    if (fd < 0) {
        return -1;
    }
    if (read_header(fd, magic, max_payload, header) < 0) {
        result = -2;
    } else {
        remaining = header->payload_size;
        result = 0;
        while (remaining != 0) {
            unsigned int amount = remaining < sizeof(chunk) ?
                remaining : sizeof(chunk);
            if (read_fully(fd, chunk, amount) < 0) {
                result = -3;
                break;
            }
            crc = crc32_update(crc, chunk, amount);
            remaining -= amount;
        }
        if (result == 0 && ~crc != header->payload_crc) {
            result = -4;
        }
    }
    sceIoClose(fd);
    return result;
}

static int write_slot(const char *path, RsDiskHeader *header,
                      const void *first, unsigned int first_size,
                      const void *second, unsigned int second_size) {
    SceUID fd;
    int result = -1;
    if (header->payload_size != first_size + second_size) {
        return -1;
    }
    header->payload_crc = crc32_parts(first, first_size, second, second_size);
    fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        return -2;
    }

    if (write_fully(fd, header, sizeof(*header)) < 0) {
        result = -3;
    } else if (write_fully(fd, first, first_size) < 0 ||
               write_fully(fd, second, second_size) < 0) {
        result = -4;
    } else {
        result = 0;
    }
    if (sceIoClose(fd) < 0) return -5;
    return result;
}

static int load_inventory_slot(const char *root, unsigned int slot,
                               RsInventory *inventory) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    unsigned int category_bytes;
    unsigned int item_bytes;
    SceUID fd;
    int result = -1;
    build_slot_path(path, sizeof(path), root, "inventory", slot);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    if (read_header(fd, RS_INVENTORY_MAGIC, RS_INVENTORY_PAYLOAD_MAX,
                    &header) < 0 ||
        header.category_count > RS_MAX_CATEGORIES ||
        header.item_count > RS_MAX_ITEMS) {
        result = -2;
    } else {
        category_bytes = header.category_count * sizeof(RsCategoryRecord);
        item_bytes = header.item_count * sizeof(RsItemRecord);
        if (header.payload_size != category_bytes + item_bytes) {
            result = -3;
        } else {
            rs_inventory_clear(inventory);
            if (read_fully(fd, inventory->categories, category_bytes) < 0 ||
                read_fully(fd, inventory->items, item_bytes) < 0) {
                result = -4;
            } else if (crc32_parts(inventory->categories, category_bytes,
                                   inventory->items, item_bytes) !=
                       header.payload_crc) {
                result = -5;
            } else {
                inventory->generation = header.generation;
                inventory->category_count = header.category_count;
                inventory->item_count = header.item_count;
                result = valid_inventory(inventory) ? 0 : -6;
            }
        }
    }
    sceIoClose(fd);
    if (result < 0) {
        rs_inventory_clear(inventory);
    }
    return result;
}

static int probe_inventory_slot(const char *root, unsigned int slot,
                                uint32_t *generation) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    unsigned int expected_size;
    build_slot_path(path, sizeof(path), root, "inventory", slot);
    if (probe_slot(path, RS_INVENTORY_MAGIC, RS_INVENTORY_PAYLOAD_MAX,
                   &header) < 0) {
        return -1;
    }
    if (header.category_count > RS_MAX_CATEGORIES ||
        header.item_count > RS_MAX_ITEMS) {
        return -2;
    }
    expected_size = header.category_count * sizeof(RsCategoryRecord) +
                    header.item_count * sizeof(RsItemRecord);
    if (header.payload_size != expected_size) {
        return -3;
    }
    *generation = header.generation;
    return 0;
}

int rs_store_load_inventory(const char *state_root, RsInventory *inventory) {
    uint32_t best_generation = 0;
    unsigned int best_slot = 0;
    int have_best = 0;
    unsigned int slot;
    rs_inventory_clear(inventory);

    for (slot = 0; slot < 2; ++slot) {
        uint32_t generation = 0;
        if (probe_inventory_slot(state_root, slot, &generation) == 0 &&
            (!have_best || rs_generation_is_newer(generation,
                                                  best_generation))) {
            best_generation = generation;
            best_slot = slot;
            have_best = 1;
        }
    }
    if (have_best && (load_inventory_slot(state_root, best_slot, inventory) == 0 ||
                      load_inventory_slot(state_root, best_slot ^ 1U, inventory) == 0))
        return 0;
    /* Never take already-sorted timestamps as originals after a failed read. */
    for (slot = 0; slot < 2; ++slot) {
        char path[RS_PATH_MAX];
        SceIoStat st;
        build_slot_path(path, sizeof(path), state_root, "inventory", slot);
        if ((uint32_t)sceIoGetstat(path, &st) != 0x80010002U) return -2;
    }
    return -1;
}

int rs_store_write_inventory(const char *state_root,
                             const RsInventory *inventory) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    unsigned int category_bytes =
        inventory->category_count * sizeof(RsCategoryRecord);
    unsigned int item_bytes = inventory->item_count * sizeof(RsItemRecord);
    unsigned int slot = inventory->generation & 1U;

    if (inventory->category_count > RS_MAX_CATEGORIES ||
        inventory->item_count > RS_MAX_ITEMS || !valid_inventory(inventory)) {
        return -1;
    }

    memset(&header, 0, sizeof(header));
    header.magic = RS_INVENTORY_MAGIC;
    header.version = RS_STATE_VERSION;
    header.header_size = sizeof(header);
    header.generation = inventory->generation;
    header.payload_size = category_bytes + item_bytes;
    header.category_count = inventory->category_count;
    header.item_count = inventory->item_count;
    build_slot_path(path, sizeof(path), state_root, "inventory", slot);
    return write_slot(path, &header, inventory->categories, category_bytes,
                      inventory->items, item_bytes);
}

static int load_recent_slot(const char *root, unsigned int slot,
                            RsRecentState *recent) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    RsDiskRecent disk[RS_MAX_CATEGORIES];
    unsigned int payload_size, i;
    SceUID fd;
    int result = -1;
    build_slot_path(path, sizeof(path), root, "recent", slot);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    if (read_header(fd, RS_RECENT_MAGIC, RS_RECENT_PAYLOAD_MAX, &header) < 0 ||
        header.category_count > RS_MAX_CATEGORIES) {
        result = -2;
    } else {
        payload_size = header.category_count * sizeof(RsDiskRecent);
        if (header.payload_size != payload_size) {
            result = -3;
        } else {
            memset(recent, 0, sizeof(*recent));
            if (read_fully(fd, disk, payload_size) < 0) {
                result = -4;
            } else if (rs_crc32(disk, payload_size) !=
                       header.payload_crc) {
                result = -5;
            } else {
                recent->generation = header.generation;
                recent->inventory_generation = header.related_generation;
                recent->category_count = header.category_count;
                for (i = 0; i < header.category_count; ++i) {
                    const RsDiskRecent *d = &disk[i];
                    uint16_t *ids = recent->categories[i].recent;
                    if (d->pending_count > 4 || (!d->pending_count &&
                        d->extra_count > RS_RECENT_SLOTS - 3)) break;
                    memset(ids, 0xff, sizeof(recent->categories[i].recent));
                    memcpy(ids, d->first, sizeof(d->first));
                    if (!d->pending_count)
                        memcpy(ids + 3, d->extra, d->extra_count * sizeof(*ids));
                }
                result = i == header.category_count && valid_recent(recent, NULL) ? 0 : -6;
            }
        }
    }
    sceIoClose(fd);
    if (result < 0) {
        memset(recent, 0, sizeof(*recent));
    }
    return result;
}

int rs_store_load_matching(const char *state_root, const RsInventory *inventory,
                           RsRecentState *recent) {
    RsRecentState candidate;
    int have_best = 0;
    unsigned int slot;
    memset(recent, 0, sizeof(*recent));

    for (slot = 0; slot < 2; ++slot) {
        if (load_recent_slot(state_root, slot, &candidate) == 0 &&
            (!inventory || rs_recent_matches(&candidate, inventory)) &&
            (!have_best || rs_generation_is_newer(candidate.generation,
                                                  recent->generation))) {
            memcpy(recent, &candidate, sizeof(*recent));
            have_best = 1;
        }
    }
    return have_best ? 0 : -1;
}

int rs_store_load_recent(const char *root, RsRecentState *recent) {
    return rs_store_load_matching(root, NULL, recent);
}

/* If power was lost after committing the history but before demoting the
 * last title, the pending launch now looks like a repeat. Only reuse the
 * previous slot if replaying that launch produces the current queue. */
void rs_restore_prior_queue(const char *root, const RsInventory *inventory,
                            const RsRecentState *current, uint16_t launched,
                            unsigned int keep, RsRecentCategory *before) {
    RsRecentState previous;
    RsRecentPlan plan;
    unsigned int category;
    uint32_t generation = current->generation - 1U;
    if (!keep || keep > RS_RECENT_SLOTS || launched >= inventory->item_count ||
        before->recent[0] != launched || before->recent[keep-1] == RS_NO_ITEM)
        return;
    category = inventory->items[launched].category_index;
    if (load_recent_slot(root, generation & 1U, &previous) ||
        previous.generation != generation || !rs_recent_matches(&previous, inventory) ||
        category >= previous.category_count ||
        rs_plan_recent_update(previous.categories[category].recent, launched, keep, &plan) ||
        memcmp(plan.recent, before->recent, sizeof(plan.recent))) return;
    *before = previous.categories[category];
}

int rs_store_write_recent(const char *state_root,
                          const RsRecentState *recent) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    unsigned int payload_size;
    unsigned int slot = recent->generation & 1U;

    RsDiskRecent disk[RS_MAX_CATEGORIES];
    unsigned int i;
    if (!valid_recent(recent, NULL)) return -1;
    memset(disk, 0, sizeof(disk));
    for (i = 0; i < recent->category_count; ++i) {
        const uint16_t *ids = recent->categories[i].recent;
        unsigned int j;
        memcpy(disk[i].first, ids, sizeof(disk[i].first));
        for (j = 3; j < RS_RECENT_SLOTS && ids[j] != RS_NO_ITEM; ++j)
            disk[i].extra[disk[i].extra_count++] = ids[j];
    }
    payload_size = recent->category_count * sizeof(RsDiskRecent);
    memset(&header, 0, sizeof(header));
    header.magic = RS_RECENT_MAGIC;
    header.version = RS_STATE_VERSION;
    header.header_size = sizeof(header);
    header.generation = recent->generation;
    header.payload_size = payload_size;
    header.related_generation = recent->inventory_generation;
    header.category_count = recent->category_count;
    build_slot_path(path, sizeof(path), state_root, "recent", slot);
    return write_slot(path, &header, disk, payload_size,
                      NULL, 0);
}

void rs_launch_clear(RsLaunchRecord *launch) {
    if (launch != NULL) {
        memset(launch, 0, sizeof(*launch));
    }
}

static int valid_launch_path(const char *path, uint8_t kind) {
    const char *relative;
    if (!terminated_string(path, RS_PATH_MAX) ||
        (strncmp(path, "ef0:", 4) != 0 &&
         strncmp(path, "ms0:", 4) != 0) ||
        strstr(path, "/../") != NULL) {
        return 0;
    }
    relative = path + 4;
    if (kind == RS_ITEM_ISO) {
        return strncmp(relative, "/iso/", 5) == 0;
    }
    return kind == RS_ITEM_EBOOT_DIR &&
           strncmp(relative, "/psp/game/", 10) == 0;
}

static int valid_launch(const RsLaunchRecord *launch) {
    if (launch == NULL || launch->generation == 0 ||
        launch->pending > 1 || launch->reserved != 0) {
        return 0;
    }
    if (!launch->pending) {
        return launch->kind == 0 && launch->path[0] == 0;
    }
    return valid_launch_path(launch->path, launch->kind);
}

static int load_launch_slot(const char *root, unsigned int slot,
                            RsLaunchRecord *launch) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    RsLaunchPayload payload;
    SceUID fd;
    int result = -1;

    build_slot_path(path, sizeof(path), root, "launch", slot);
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    memset(&payload, 0, sizeof(payload));
    if (read_header(fd, RS_LAUNCH_MAGIC, sizeof(payload), &header) < 0 ||
        header.payload_size != sizeof(payload) ||
        header.category_count != 0 || header.item_count != 0) {
        result = -2;
    } else if (read_fully(fd, &payload, sizeof(payload)) < 0) {
        result = -3;
    } else if (rs_crc32(&payload, sizeof(payload)) != header.payload_crc) {
        result = -4;
    } else {
        rs_launch_clear(launch);
        launch->generation = header.generation;
        launch->pending = payload.pending;
        launch->kind = payload.kind;
        launch->reserved = payload.reserved;
        memcpy(launch->path, payload.path, sizeof(launch->path));
        result = valid_launch(launch) ? 0 : -5;
    }
    sceIoClose(fd);
    if (result < 0) {
        rs_launch_clear(launch);
    }
    return result;
}

int rs_store_load_launch(const char *state_root, RsLaunchRecord *launch) {
    RsLaunchRecord candidate;
    unsigned int slot;
    int have_best = 0;

    if (state_root == NULL || launch == NULL) {
        return -1;
    }
    rs_launch_clear(launch);
    for (slot = 0; slot < 2; ++slot) {
        if (load_launch_slot(state_root, slot, &candidate) == 0 &&
            (!have_best || rs_generation_is_newer(candidate.generation,
                                                  launch->generation))) {
            memcpy(launch, &candidate, sizeof(*launch));
            have_best = 1;
        }
    }
    return have_best ? 0 : -1;
}

int rs_store_write_launch(const char *state_root,
                          const RsLaunchRecord *launch) {
    char path[RS_PATH_MAX];
    RsDiskHeader header;
    RsLaunchPayload payload;
    unsigned int slot;

    if (state_root == NULL || !valid_launch(launch)) {
        return -1;
    }
    memset(&header, 0, sizeof(header));
    memset(&payload, 0, sizeof(payload));
    payload.pending = launch->pending;
    payload.kind = launch->kind;
    payload.reserved = launch->reserved;
    memcpy(payload.path, launch->path, sizeof(payload.path));
    header.magic = RS_LAUNCH_MAGIC;
    header.version = RS_STATE_VERSION;
    header.header_size = sizeof(header);
    header.generation = launch->generation;
    header.payload_size = sizeof(payload);
    slot = launch->generation & 1U;
    build_slot_path(path, sizeof(path), state_root, "launch", slot);
    return write_slot(path, &header, &payload, sizeof(payload), NULL, 0);
}

int rs_store_consume_launch(const char *state_root,
                            const RsLaunchRecord *launch) {
    RsLaunchRecord consumed;
    if (state_root == NULL || launch == NULL || !launch->pending ||
        !valid_launch(launch)) {
        return -1;
    }
    rs_launch_clear(&consumed);
    consumed.generation = launch->generation + 1U;
    if (consumed.generation == 0) {
        consumed.generation = 1;
    }
    return rs_store_write_launch(state_root, &consumed);
}

static char *trim(char *text) {
    char *end;
    while (*text == ' ' || *text == '\t') ++text;
    end = text + strlen(text);
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = 0;
    return text;
}

int rs_read_options(const char *root, RsOptions *options) {
    char path[RS_PATH_MAX], buffer[514];
    char *line;
    unsigned int seen = 0;
    RsOptions parsed = {RS_DEFAULT_COUNT, 0, 1};
    SceIoStat st;
    SceUID fd;
    int status;
    *options = parsed;
    snprintf(path, sizeof(path), "%s/RecentSort.ini", root);
    status = sceIoGetstat(path, &st);
    if ((uint32_t)status == 0x80010002U) return 0;
    if (status < 0 || st.st_size < 0 || st.st_size > 512 || FIO_S_ISDIR(st.st_mode)) return -1;
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return -1;
    status = read_fully(fd, buffer, (unsigned int)st.st_size);
    if (!status) status = sceIoRead(fd, buffer + st.st_size, 1);
    if (sceIoClose(fd) < 0 || status || memchr(buffer, 0, (size_t)st.st_size)) return -1;
    buffer[st.st_size] = 0;
    line = buffer;
    if (st.st_size >= 3 && !memcmp(line, "\xef\xbb\xbf", 3)) line += 3;
    while (line) {
        char *next = strchr(line, '\n'), *comment, *key, *value;
        unsigned int n = 0, bit;
        if (next) *next++ = 0;
        comment = strpbrk(line, "#;");
        if (comment) *comment = 0;
        key = trim(line);
        line = next;
        if (!*key) continue;
        value = strchr(key, '=');
        if (!value) return -1;
        *value++ = 0;
        key = trim(key);
        value = trim(value);
        if (!*value) return -1;
        while (*value) {
            if (*value < '0' || *value > '9') return -1;
            n = n * 10U + (unsigned int)(*value++ - '0');
            if (n > RS_RECENT_SLOTS) return -1;
        }
        if (!rs_ascii_casecmp(key, "recent_count")) {
            parsed.recent_count = n;
            bit = 1;
        } else if (!rs_ascii_casecmp(key, "sort_folders") && n <= 1) {
            parsed.sort_folders = (int)n;
            bit = 2;
        } else if (!rs_ascii_casecmp(key, "fast_return") && n <= 1) {
            parsed.fast_return = (int)n;
            bit = 4;
        } else return -1;
        if (seen & bit) return -1;
        seen |= bit;
    }
    *options = parsed;
    return 0;
}

/* CAT_ parents are separate from EBOOT title directories. A logical
 * category may have two physical directories with different original mtimes.
 * Use the spare VSH scan block, never GAME/POPS memory or the worker stack. */
#define RS_FOLDER_MAGIC UINT32_C(0x44465352)
typedef struct RsFolder {
    char name[RS_CATEGORY_MAX];
    uint64_t original[2];
    uint32_t rank;
    uint32_t reserved;
} RsFolder;

typedef struct RsFolders {
    uint64_t anchor;
    char device[RS_DEVICE_MAX];
    uint8_t size;
    uint16_t reserved;
    RsFolder entries[RS_MAX_CATEGORIES];
} RsFolders;
_Static_assert(2 * sizeof(RsFolders) <= sizeof(RsInventory), "VSH scratch");

static int folder_slot(const char *path, RsFolders *list, const char *device,
                       uint32_t *generation) {
    RsDiskHeader header;
    SceIoStat st;
    SceUID fd;
    unsigned int i;
    int ok;
    int status = sceIoGetstat(path, &st);
    if ((uint32_t)status == 0x80010002U) return 0;
    if (status < 0 || st.st_size != (int)(sizeof(header) + sizeof(*list))) return -1;
    fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return -1;
    ok = !read_header(fd, RS_FOLDER_MAGIC, sizeof(*list), &header) &&
         header.payload_size == sizeof(*list) &&
         !read_fully(fd, list, sizeof(*list)) &&
         rs_crc32(list, sizeof(*list)) == header.payload_crc;
    if (sceIoClose(fd) < 0 || !ok || !valid_device(list->device) ||
        strcmp(list->device, device) || list->size > RS_MAX_CATEGORIES ||
        (list->size && !list->anchor)) return -1;
    for (i = 0; i < list->size; ++i) {
        const RsFolder *entry = &list->entries[i];
        if (!terminated_string(entry->name, RS_CATEGORY_MAX) ||
            strncmp(entry->name, "cat_", 4) || !valid_component(entry->name) ||
            entry->rank > RS_RECENT_SLOTS ||
            (i && strcmp(list->entries[i-1].name, entry->name) >= 0)) return -1;
    }
    *generation = header.generation;
    return 1;
}

static int folder_time(const char *device, const char *name, unsigned int side,
                       uint64_t *observed, uint64_t target) {
    char path[RS_PATH_MAX];
    SceIoStat st;
    uint64_t tick;
    int rc;
    snprintf(path, sizeof(path), "%s/%s/%s", device, side ? "PSP/GAME" : "ISO", name);
    rc = sceIoGetstat(path, &st);
    if ((uint32_t)rc == 0x80010002U) return 0;
    if (rc < 0 || !FIO_S_ISDIR(st.st_mode) ||
        sceRtcGetTick(&st.sce_st_mtime, &tick) < 0 || !tick) return -1;
    if (observed) *observed = tick;
    if (target && target != tick) {
        if (sceRtcSetTick(&st.sce_st_mtime, &target) < 0 ||
            sceIoChstat(path, &st, 0x20) < 0) return -1;
    }
    return 1;
}

static int save_folders(const char *root, const RsFolders *list,
                        uint32_t generation, RsFolders *check) {
    RsDiskHeader header;
    uint32_t verified;
    char path[RS_PATH_MAX];
    memset(&header, 0, sizeof(header));
    header.magic = RS_FOLDER_MAGIC;
    header.version = RS_STATE_VERSION;
    header.header_size = sizeof(header);
    header.payload_size = sizeof(*list);
    header.generation = generation;
    build_slot_path(path, sizeof(path), root, "folders", generation & 1U);
    if (write_slot(path, &header, list, sizeof(*list), NULL, 0) ||
        folder_slot(path, check, list->device, &verified) != 1 ||
        verified != generation || memcmp(check, list, sizeof(*list))) return -1;
    return 0;
}

/* Null inventory releases folder ownership. Save the cleared record only
 * after restoring both locations, so an interrupted restore can be retried. */
int rs_update_folders(const char *root, const char *device,
                      const RsInventory *inventory, int promoted_category,
                      uint64_t step, unsigned int count, void *scratch) {
    RsFolders *old = scratch, *next = old + 1;
    unsigned int i, j, side;
    unsigned int ranks[RS_RECENT_SLOTS + 1U] = {0};
    uint32_t generation = 0, prior_rank = 0;
    int found = 0, invalid = 0, promoted = -1, copies = 0, originals_changed = 0;
    if (!step || count > RS_RECENT_SLOTS ||
        (inventory && !rs_inventory_owned(inventory, device))) return -1;
    for (i = 0; i < 2; ++i) {
        char path[RS_PATH_MAX];
        uint32_t gen;
        int rc;
        build_slot_path(path, sizeof(path), root, "folders", i);
        rc = folder_slot(path, next, device, &gen);
        if (rc < 0) invalid = 1;
        if (rc > 0) ++copies;
        if (rc > 0 && (!found || rs_generation_is_newer(gen, generation))) {
            memcpy(old, next, sizeof(*old));
            generation = gen;
            found = 1;
        }
    }
    if (invalid && !found) return -2;
    if (!found) memset(old, 0, sizeof(*old));
    memset(next, 0, sizeof(*next));
    memcpy(next->device, device, RS_DEVICE_MAX);
    if (!inventory) {
        if (!old->size) return 0;
        for (i = 0; i < old->size; ++i) {
            RsFolder *f = &old->entries[i];
            for (side = 0; side < 2; ++side)
                if (f->original[side] && folder_time(device, f->name, side,
                    NULL, f->original[side]) < 0) return -3;
        }
        return save_folders(root, next, generation + 1U, old);
    }
    next->anchor = old->anchor;
    if (!next->anchor) {
        if (sceRtcGetCurrentTick(&next->anchor) < 0) return -4;
        next->anchor -= next->anchor % step;
    }
    if (next->anchor <= RS_MAX_CATEGORIES * step ||
        next->anchor > UINT64_MAX - RS_RECENT_SLOTS * step) return -4;
    for (i = 0; i < inventory->category_count; ++i) {
        const char *name = inventory->categories[i].name;
        RsFolder *entry;
        if (strncmp(name, "cat_", 4)) continue;
        if (!valid_component(name)) return -5;
        entry = &next->entries[next->size];
        strcpy(entry->name, name);
        for (j = 0; j < old->size; ++j) {
            if (!strcmp(old->entries[j].name, name)) {
                *entry = old->entries[j];
                break;
            }
        }
        for (side = 0; side < 2; ++side) {
            uint64_t observed = 0;
            int rc = folder_time(device, name, side, &observed, 0);
            if (rc < 0) return -5;
            if (rc && !entry->original[side]) originals_changed = 1;
            if (!rc || !entry->original[side]) entry->original[side] = observed;
        }
        if (!entry->original[0] && !entry->original[1]) return -5;
        if ((int)i == promoted_category) {
            promoted = next->size;
            prior_rank = entry->rank;
        }
        ++next->size;
    }
    /* Compact ranks after category removal, then promote the launch. */
    for (i = 0; i < next->size; ++i)
        if (next->entries[i].rank) ranks[next->entries[i].rank] = 1;
    for (i = 1; i <= RS_RECENT_SLOTS; ++i) ranks[i] += ranks[i-1];
    for (i = 0; i < next->size; ++i) {
        RsFolder *f = &next->entries[i];
        unsigned int rank = ranks[f->rank];
        if ((int)i == promoted) rank = 1;
        else if (promoted >= 0 && rank && (!prior_rank || f->rank < prior_rank)) ++rank;
        f->rank = rank <= count ? rank : 0;
    }
    /* Restore a category that became empty before dropping its record. */
    for (i = 0; i < old->size; ++i) {
        RsFolder *f = &old->entries[i];
        for (j = 0; j < next->size; ++j)
            if (!strcmp(next->entries[j].name, f->name)) break;
        if (j != next->size) continue;
        for (side = 0; side < 2; ++side)
            if (f->original[side] && folder_time(device, f->name, side,
                NULL, f->original[side]) < 0) return -6;
    }
    if (!old->size && !next->size) return 0;
    /* Keep two verified copies of every new original before changing it.
     * Ordinary promotions still cost only one alternating write. */
    if (copies < 2 || memcmp(old, next, sizeof(*next))) {
        if (save_folders(root, next, ++generation, old)) return -7;
        if ((originals_changed || !copies) &&
            save_folders(root, next, ++generation, old)) return -7;
    }
    for (i = 0; i < next->size; ++i) {
        const RsFolder *f = &next->entries[i];
        uint64_t target = f->rank ? next->anchor + (count + 1U - f->rank) * step
                                  : next->anchor - i * step;
        for (side = 0; side < 2; ++side)
            if (f->original[side] && folder_time(device, f->name, side,
                NULL, target) != 1) return -8;
    }
    return 0;
}
