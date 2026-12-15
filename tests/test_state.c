#define _GNU_SOURCE

#include "recent_sort_state.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DISK_HEADER_SIZE 28L

static void slot_path(char out[512], const char *root, const char *base,
                      unsigned int slot) {
    int length = snprintf(out, 512, "%s/%s.%u", root, base, slot);
    assert(length > 0 && length < 512);
}

static void corrupt_payload_byte(const char *path) {
    FILE *file = fopen(path, "r+b");
    int value;
    assert(file != NULL);
    assert(fseek(file, DISK_HEADER_SIZE + 3L, SEEK_SET) == 0);
    value = fgetc(file);
    assert(value != EOF);
    assert(fseek(file, -1L, SEEK_CUR) == 0);
    assert(fputc(value ^ 0x5A, file) != EOF);
    assert(fclose(file) == 0);
}

static void truncate_payload(const char *path) {
    FILE *file = fopen(path, "r+b");
    int fd;
    assert(file != NULL);
    fd = fileno(file);
    assert(ftruncate(fd, DISK_HEADER_SIZE + 5L) == 0);
    assert(fclose(file) == 0);
}

static void make_inventory(RsInventory *inventory, uint32_t generation) {
    memset(inventory, 0, sizeof(*inventory));
    inventory->generation = generation;
    inventory->category_count = 1;
    inventory->item_count = 2;
    snprintf(inventory->categories[0].device, RS_DEVICE_MAX, "ms0:");
    snprintf(inventory->categories[0].name, RS_CATEGORY_MAX, "cat_iso");
    inventory->categories[0].anchor_tick = 9000000;
    snprintf(inventory->items[0].path, RS_PATH_MAX,
             "ms0:/iso/cat_iso/alpha.cso");
    inventory->items[0].original_tick = 100;
    inventory->items[0].alpha_tick = 200;
    inventory->items[0].kind = RS_ITEM_ISO;
    snprintf(inventory->items[1].path, RS_PATH_MAX,
             "ms0:/iso/cat_iso/beta.iso");
    inventory->items[1].original_tick = 300;
    inventory->items[1].alpha_tick = 400;
    inventory->items[1].kind = RS_ITEM_ISO;
}

static void test_inventory_fallback(const char *root) {
    RsInventory first;
    RsInventory second;
    RsInventory loaded;
    char newest[512];

    make_inventory(&first, 1);
    assert(rs_store_write_inventory(root, &first) == 0);
    assert(rs_store_load_inventory(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);

    make_inventory(&second, 2);
    second.items[1].alpha_tick = 450;
    assert(rs_store_write_inventory(root, &second) == 0);
    assert(rs_store_load_inventory(root, &loaded) == 0);
    assert(memcmp(&second, &loaded, sizeof(second)) == 0);

    slot_path(newest, root, "inventory", 0);
    corrupt_payload_byte(newest);
    assert(rs_store_load_inventory(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);

    assert(rs_store_write_inventory(root, &second) == 0);
    truncate_payload(newest);
    assert(rs_store_load_inventory(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);
}

static void test_recent_fallback(const char *root) {
    RsInventory inventory;
    RsRecentState first;
    RsRecentState second;
    RsRecentState loaded;
    char newest[512];

    make_inventory(&inventory, 7);
    rs_recent_clear(&first, &inventory);
    first.generation = 1;
    first.categories[0].recent[0] = 0;
    assert(rs_store_write_recent(root, &first) == 0);

    second = first;
    second.generation = 2;
    second.categories[0].recent[0] = 1;
    second.categories[0].recent[1] = 0;
    assert(rs_store_write_recent(root, &second) == 0);
    assert(rs_store_load_recent(root, &loaded) == 0);
    assert(memcmp(&second, &loaded, sizeof(second)) == 0);

    slot_path(newest, root, "recent", 0);
    corrupt_payload_byte(newest);
    assert(rs_store_load_recent(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);
}

static void make_launch(RsLaunchRecord *launch, uint32_t generation,
                        const char *path, uint8_t kind) {
    rs_launch_clear(launch);
    launch->generation = generation;
    launch->pending = 1;
    launch->kind = kind;
    snprintf(launch->path, sizeof(launch->path), "%s", path);
}

static void test_launch_fallback_and_consumption(const char *root) {
    RsLaunchRecord first;
    RsLaunchRecord second;
    RsLaunchRecord loaded;
    char newest[512];

    make_launch(&first, 1, "ms0:/iso/cat_iso/alpha.cso", RS_ITEM_ISO);
    assert(rs_store_write_launch(root, &first) == 0);
    assert(rs_store_load_launch(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);

    make_launch(&second, 2, "ms0:/psp/game/cat_apps/tool",
                RS_ITEM_EBOOT_DIR);
    assert(rs_store_write_launch(root, &second) == 0);
    assert(rs_store_load_launch(root, &loaded) == 0);
    assert(memcmp(&second, &loaded, sizeof(second)) == 0);

    slot_path(newest, root, "launch", 0);
    corrupt_payload_byte(newest);
    assert(rs_store_load_launch(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);

    assert(rs_store_write_launch(root, &second) == 0);
    truncate_payload(newest);
    assert(rs_store_load_launch(root, &loaded) == 0);
    assert(memcmp(&first, &loaded, sizeof(first)) == 0);

    assert(rs_store_write_launch(root, &second) == 0);
    assert(rs_store_consume_launch(root, &second) == 0);
    assert(rs_store_load_launch(root, &loaded) == 0);
    assert(loaded.generation == 3);
    assert(loaded.pending == 0 && loaded.kind == 0 && loaded.path[0] == 0);

    make_launch(&second, 4, "ms0:/../bad.iso", RS_ITEM_ISO);
    assert(rs_store_write_launch(root, &second) < 0);
    make_launch(&second, 0, "ms0:/iso/cat_iso/bad.iso", RS_ITEM_ISO);
    assert(rs_store_write_launch(root, &second) < 0);
}

int main(void) {
    char parent[] = "/tmp/recent-sort-state-XXXXXX";
    char root[512];
    char path[512];
    unsigned int slot;

    assert(mkdtemp(parent) != NULL);
    assert(snprintf(root, sizeof(root), "%s/state", parent) > 0);
    assert(rs_store_ensure_directory(root) == 0);
    assert(rs_store_ensure_directory(root) == 0);

    test_inventory_fallback(root);
    test_recent_fallback(root);
    test_launch_fallback_and_consumption(root);

    for (slot = 0; slot < 2; ++slot) {
        slot_path(path, root, "inventory", slot);
        unlink(path);
        slot_path(path, root, "recent", slot);
        unlink(path);
        slot_path(path, root, "launch", slot);
        unlink(path);
    }
    assert(rmdir(root) == 0);
    assert(rmdir(parent) == 0);
    puts("recent_sort_state: all tests passed");
    return 0;
}
