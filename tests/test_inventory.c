#define _GNU_SOURCE

#include "mock_psp.h"
#include "recent_sort_inventory.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TEST_STEP UINT64_C(10000000)

static void make_directory(const char *path) {
    assert(mkdir(path, 0777) == 0);
}

static void make_file(const char *path) {
    FILE *file = fopen(path, "wb");
    assert(file != NULL);
    assert(fclose(file) == 0);
}

static int find_category(const RsInventory *inventory, const char *device,
                         const char *name) {
    unsigned int index;
    for (index = 0; index < inventory->category_count; ++index) {
        if (strcmp(inventory->categories[index].device, device) == 0 &&
            strcmp(inventory->categories[index].name, name) == 0) {
            return (int)index;
        }
    }
    return -1;
}

static uint64_t current_item_tick(const RsItemRecord *item) {
    uint64_t tick = 0;
    assert(mock_psp_get_tick(item->path, item->kind == RS_ITEM_ISO, &tick) == 0);
    return tick;
}

static void launch_item(const RsInventory *inventory, RsRecentState *recent,
                        uint16_t item_index) {
    assert(rs_queue_launch(inventory, recent, inventory->items[item_index].path,
                           inventory->items[item_index].kind, 3) >= 0);
    assert(rs_repair_all_timestamps(inventory, recent, TEST_STEP, 3) == 0);
}

static void verify_active_order(const RsInventory *inventory,
                                const RsRecentState *recent) {
    unsigned int item;
    for (item = 0; item < inventory->item_count; ++item) {
        const RsItemRecord *current = &inventory->items[item];
        const RsRecentCategory *category =
            &recent->categories[current->category_index];
        uint64_t wanted = current->alpha_tick;
        unsigned int slot;
        for (slot = 0; slot < RS_RECENT_SLOTS; ++slot) {
            if (category->recent[slot] == item) {
                wanted = rs_tick_for_position(
                    inventory->categories[current->category_index].anchor_tick,
                    TEST_STEP, (uint8_t)(RS_TARGET_RECENT_1 + slot), 3);
            }
        }
        assert(current_item_tick(current) == wanted);
    }
}

static void build_tree(void) {
    make_directory("ef0:");
    make_directory("ef0:/ISO");
    make_directory("ef0:/ISO/cat_rpg");
    make_file("ef0:/ISO/cat_rpg/alpha.cso");
    make_file("ef0:/ISO/cat_rpg/omega.iso");
    make_file("ef0:/ISO/cat_rpg/zelda.iso");
    make_file("ef0:/ISO/cat_rpg/悪魔城ドラキュラ.cso");
    make_file("ef0:/ISO/cat_rpg/ignored.txt");
    make_directory("ef0:/PSP");
    make_directory("ef0:/PSP/GAME");
    make_directory("ef0:/PSP/GAME/cat_rpg");
    make_directory("ef0:/PSP/GAME/cat_rpg/homebrew");
    make_file("ef0:/PSP/GAME/cat_rpg/homebrew/EBOOT.PBP");

    make_directory("ms0:");
    make_directory("ms0:/ISO");
    make_directory("ms0:/ISO/cat_rpg");
    make_file("ms0:/ISO/cat_rpg/beta.iso");
    make_directory("ms0:/PSP");
    make_directory("ms0:/PSP/GAME");
    make_directory("ms0:/PSP/GAME/cat_psx");
    make_directory("ms0:/PSP/GAME/cat_psx/chrono");
    make_file("ms0:/PSP/GAME/cat_psx/chrono/EBOOT.PBP");
    make_directory("ms0:/PSP/GAME/utility");
    make_file("ms0:/PSP/GAME/utility/EBOOT.PBP");
}

static void remove_tree(void) {
    unlink("ef0:/ISO/cat_rpg/alpha.cso");
    unlink("ef0:/ISO/cat_rpg/omega.iso");
    unlink("ef0:/ISO/cat_rpg/zelda.iso");
    unlink("ef0:/ISO/cat_rpg/悪魔城ドラキュラ.cso");
    unlink("ef0:/ISO/cat_rpg/ignored.txt");
    unlink("ef0:/PSP/GAME/cat_rpg/homebrew/EBOOT.PBP");
    rmdir("ef0:/PSP/GAME/cat_rpg/homebrew");
    rmdir("ef0:/PSP/GAME/cat_rpg");
    rmdir("ef0:/PSP/GAME");
    rmdir("ef0:/PSP");
    rmdir("ef0:/ISO/cat_rpg");
    rmdir("ef0:/ISO");
    rmdir("ef0:");

    unlink("ms0:/ISO/cat_rpg/beta.iso");
    unlink("ms0:/PSP/GAME/cat_psx/chrono/EBOOT.PBP");
    unlink("ms0:/PSP/GAME/utility/EBOOT.PBP");
    rmdir("ms0:/PSP/GAME/cat_psx/chrono");
    rmdir("ms0:/PSP/GAME/cat_psx");
    rmdir("ms0:/PSP/GAME/utility");
    rmdir("ms0:/PSP/GAME");
    rmdir("ms0:/PSP");
    rmdir("ms0:/ISO/cat_rpg");
    rmdir("ms0:/ISO");
    rmdir("ms0:");
}

int main(void) {
    char original_directory[1024];
    char temporary[] = "/tmp/recent-sort-inventory-XXXXXX";
    RsInventory scanned;
    RsInventory ef_only;
    RsInventory ms_only;
    RsInventory updated;
    RsRecentState recent;
    RsRecentState updated_recent;
    uint64_t originals[RS_MAX_ITEMS];
    int ef_rpg;
    int ms_rpg;
    int alpha;
    int homebrew;
    int omega;
    int zelda;
    int japanese;
    int puyo;
    unsigned int item;

    assert(getcwd(original_directory, sizeof(original_directory)) != NULL);
    assert(mkdtemp(temporary) != NULL);
    assert(chdir(temporary) == 0);
    mock_psp_reset();
    build_tree();

    assert(rs_scan_inventory_device(&ef_only, "ef0:") == 0);
    assert(ef_only.category_count == 1);
    assert(ef_only.item_count == 5);
    for (item = 0; item < ef_only.item_count; ++item) {
        assert(strncmp(ef_only.items[item].path, "ef0:", 4) == 0);
    }
    japanese = rs_find_inventory_item(
        &ef_only, "ef0:/iso/cat_rpg/悪魔城ドラキュラ.cso", RS_ITEM_ISO);
    assert(japanese >= 0);
    assert(link("ef0:/ISO/cat_rpg/悪魔城ドラキュラ.cso",
                "ef0:/ISO/cat_rpg/AKUMA~1.CSO") == 0);
    assert(rs_find_inventory_item(
        &ef_only, "ef0:/iso/cat_rpg/akuma~1.cso", RS_ITEM_ISO) == japanese);
    assert(unlink("ef0:/ISO/cat_rpg/AKUMA~1.CSO") == 0);
    assert(rs_scan_inventory_device(&ms_only, "ms0:") == 0);
    assert(ms_only.category_count == 3);
    assert(ms_only.item_count == 3);
    for (item = 0; item < ms_only.item_count; ++item) {
        assert(strncmp(ms_only.items[item].path, "ms0:", 4) == 0);
    }
    assert(rs_scan_inventory_device(&ms_only, "bad:") < 0);

    assert(rs_scan_inventory(&scanned) == 0);
    assert(scanned.category_count == 4);
    assert(scanned.item_count == 8);
    ef_rpg = find_category(&scanned, "ef0:", "cat_rpg");
    ms_rpg = find_category(&scanned, "ms0:", "cat_rpg");
    assert(ef_rpg >= 0 && ms_rpg >= 0 && ef_rpg != ms_rpg);

    assert(rs_prepare_inventory(&scanned, NULL, NULL, &recent,
                                TEST_STEP) == 0);
    assert(recent.category_count == scanned.category_count);
    for (item = 0; item < scanned.item_count; ++item) {
        originals[item] = scanned.items[item].original_tick;
        assert(originals[item] != 0);
    }
    assert(rs_repair_all_timestamps(&scanned, &recent, TEST_STEP, 3) == 0);
    verify_active_order(&scanned, &recent);

    /* Simulate a fractional legacy timestamp that FAT rounded down. */
    {
        unsigned int before = mock_psp_chstat_count();
        scanned.items[0].alpha_tick += 1999999;
        assert(!rs_repair_all_timestamps(&scanned, &recent, TEST_STEP, 3));
        assert(mock_psp_chstat_count() == before);
        scanned.items[0].alpha_tick -= 1999999;
        RsRecentState invalid = recent;
        invalid.categories[ms_rpg].recent[0] = 0;
        assert(rs_repair_all_timestamps(&scanned, &invalid, TEST_STEP, 3) < 0);
        assert(mock_psp_chstat_count() == before);
    }

    alpha = rs_find_inventory_item(
        &scanned, "ef0:/iso/cat_rpg/alpha.cso", RS_ITEM_ISO);
    homebrew = rs_find_inventory_item(
        &scanned, "ef0:/psp/game/cat_rpg/homebrew", RS_ITEM_EBOOT_DIR);
    omega = rs_find_inventory_item(
        &scanned, "ef0:/iso/cat_rpg/omega.iso", RS_ITEM_ISO);
    zelda = rs_find_inventory_item(
        &scanned, "ef0:/iso/cat_rpg/zelda.iso", RS_ITEM_ISO);
    assert(alpha >= 0 && homebrew >= 0 && omega >= 0 && zelda >= 0);

    launch_item(&scanned, &recent, (uint16_t)alpha);
    launch_item(&scanned, &recent, (uint16_t)homebrew);
    launch_item(&scanned, &recent, (uint16_t)omega);
    launch_item(&scanned, &recent, (uint16_t)zelda);
    assert(recent.categories[ef_rpg].recent[0] == zelda);
    assert(recent.categories[ef_rpg].recent[1] == omega);
    assert(recent.categories[ef_rpg].recent[2] == homebrew);
    assert(recent.categories[ms_rpg].recent[0] == RS_NO_ITEM);
    verify_active_order(&scanned, &recent);

    /* A launch added after the previous inventory is picked up by the fresh
       VSH scan before the pending path is consumed. */
    make_file("ms0:/ISO/cat_rpg/Puyo Puyo 20th Anniversary.cso");
    assert(rs_scan_inventory(&updated) == 0);
    assert(rs_prepare_inventory(&updated, &scanned, &recent, &updated_recent,
                                TEST_STEP) == 0);
    puyo = rs_find_inventory_item(
        &updated, "ms0:/iso/cat_rpg/puyo puyo 20th anniversary.cso",
        RS_ITEM_ISO);
    assert(puyo >= 0);
    assert(rs_queue_launch(
        &updated, &updated_recent,
        "ms0:/iso/cat_rpg/puyo puyo 20th anniversary.cso",
        RS_ITEM_ISO, 3) > 0);
    assert(rs_repair_all_timestamps(&updated, &updated_recent, TEST_STEP, 3) == 0);
    assert(updated_recent.categories[updated.items[puyo].category_index]
               .recent[0] == (uint16_t)puyo);
    verify_active_order(&updated, &updated_recent);
    assert(unlink("ms0:/ISO/cat_rpg/Puyo Puyo 20th Anniversary.cso") == 0);

    assert(mock_psp_chstat_count() > scanned.item_count);
    assert(rs_restore_original_timestamps(&scanned) == 0);
    for (item = 0; item < scanned.item_count; ++item) {
        assert(current_item_tick(&scanned.items[item]) == originals[item]);
    }

    remove_tree();
    assert(chdir(original_directory) == 0);
    assert(rmdir(temporary) == 0);
    puts("recent_sort_inventory: all tests passed");
    return 0;
}
