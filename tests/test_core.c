#include "recent_sort_core.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int has_change(const RsRecentPlan *plan, uint16_t item, uint8_t target) {
    unsigned int i;
    for (i = 0; i < plan->change_count; ++i) {
        if (plan->changes[i].item_index == item &&
            plan->changes[i].target_position == target) {
            return 1;
        }
    }
    return 0;
}

static void test_new_launch_displaces_fourth(void) {
    uint16_t old_recent[RS_RECENT_SLOTS] = {1, 2, 3, RS_NO_ITEM, RS_NO_ITEM,
        RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM};
    RsRecentPlan plan;
    assert(rs_plan_recent_update(old_recent, 4, 3, &plan) == 0);
    assert(plan.recent[0] == 4);
    assert(plan.recent[1] == 1);
    assert(plan.recent[2] == 2);
    assert(plan.change_count == 4);
    assert(has_change(&plan, 4, RS_TARGET_RECENT_1));
    assert(has_change(&plan, 1, RS_TARGET_RECENT_2));
    assert(has_change(&plan, 2, RS_TARGET_RECENT_3));
    assert(has_change(&plan, 3, RS_TARGET_ALPHA));
}

static void test_relaunch_middle(void) {
    uint16_t old_recent[RS_RECENT_SLOTS] = {1, 2, 3, RS_NO_ITEM, RS_NO_ITEM,
        RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM};
    RsRecentPlan plan;
    assert(rs_plan_recent_update(old_recent, 2, 3, &plan) == 0);
    assert(plan.recent[0] == 2);
    assert(plan.recent[1] == 1);
    assert(plan.recent[2] == 3);
    assert(plan.change_count == 2);
    assert(has_change(&plan, 2, RS_TARGET_RECENT_1));
    assert(has_change(&plan, 1, RS_TARGET_RECENT_2));
}

static void test_relaunch_top_is_noop(void) {
    uint16_t old_recent[RS_RECENT_SLOTS] = {1, 2, 3, RS_NO_ITEM, RS_NO_ITEM,
        RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM};
    RsRecentPlan plan;
    assert(rs_plan_recent_update(old_recent, 1, 3, &plan) == 0);
    assert(memcmp(plan.recent, old_recent, sizeof(old_recent)) == 0);
    assert(plan.change_count == 0);
}

static void test_partial_queue(void) {
    uint16_t old_recent[RS_RECENT_SLOTS] = {1, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM,
        RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM, RS_NO_ITEM};
    RsRecentPlan plan;
    assert(rs_plan_recent_update(old_recent, 2, 3, &plan) == 0);
    assert(plan.recent[0] == 2);
    assert(plan.recent[1] == 1);
    assert(plan.recent[2] == RS_NO_ITEM);
    assert(plan.change_count == 2);
}

static void test_helpers(void) {
    char path[] = "MS0:\\ISO\\CAT_RPG\\Game.CSO/";
    const char crc_text[] = "123456789";

    rs_normalize_path(path);
    assert(strcmp(path, "ms0:/iso/cat_rpg/game.cso") == 0);
    assert(rs_ascii_casecmp("Alpha", "alpha") == 0);
    assert(rs_ascii_casecmp("Alpha", "Beta") < 0);
    assert(rs_crc32(crc_text, 9) == UINT32_C(0xCBF43926));
    assert(rs_generation_is_newer(1, UINT32_MAX));
    assert(rs_tick_for_position(1000, 10, RS_TARGET_RECENT_1, 3) == 1030);
    assert(rs_tick_for_position(1000, 10, RS_TARGET_RECENT_3, 3) == 1010);
}

int main(void) {
    test_new_launch_displaces_fourth();
    test_relaunch_middle();
    test_relaunch_top_is_noop();
    test_partial_queue();
    test_helpers();
    for (unsigned int count = 0; count <= RS_RECENT_SLOTS; ++count) {
        uint16_t old[RS_RECENT_SLOTS];
        RsRecentPlan plan;
        memset(old, 0xff, sizeof(old));
        for (uint16_t launch = 0; launch < 25; ++launch) {
            assert(!rs_plan_recent_update(old, launch, count, &plan));
            for (unsigned int slot = 0; slot < RS_RECENT_SLOTS; ++slot)
                assert(plan.recent[slot] == (slot < count && slot <= launch ?
                    (uint16_t)(launch - slot) : RS_NO_ITEM));
            memcpy(old, plan.recent, sizeof(old));
        }
        assert(rs_plan_recent_update(old, 25, 11, &plan) < 0);
    }
    puts("recent_sort_core: all tests passed");
    return 0;
}
