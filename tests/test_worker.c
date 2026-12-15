#define _GNU_SOURCE
#define RS_HOST_TEST
#include "../src/recent_sort_plugin.c"
#include "mock_psp.h"
#include <sys/stat.h>
#include <unistd.h>

#define ROOT "ms0:/seplugins/RecentSort"
#define CFG ROOT "/RecentSort.ini"
#define ALPHA "ms0:/ISO/cat_alpha"
#define RPG "ms0:/ISO/cat_rpg"
#define ALT "ms0:/PSP/GAME/cat_rpg"
#define GAME ALT "/homebrew"
#define ISO RPG "/09.iso"
extern const char *mock_fail_write, *mock_fail_path;

static void put(const char *path, const char *data) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(data, f) >= 0 && !fclose(f));
}
static uint64_t tick(const char *path, int iso) {
    uint64_t value;
    assert(!mock_psp_get_tick(path, iso, &value));
    return value;
}
static void run(int key) {
    mode = key;
    assert(!module_start(0, NULL));
    assert(!blocks[0] && !blocks[1]);
}
static void xmb(void) { run(PSP_INIT_KEYCONFIG_VSH); }
static void launch(const char *path) {
    unsigned int before = mock_psp_chstat_count();
    mock_init_file = NULL;
    mock_umd_file = path;
    run(PSP_INIT_KEYCONFIG_GAME);
    assert(mock_psp_chstat_count() == before);
}
static int pending(void) {
    RsLaunchRecord l;
    assert(!rs_store_load_launch(ROOT, &l));
    return l.pending;
}
static void cleanup(const char *dir) {
    const char *names[] = {"inventory", "recent", "launch", "folders"};
    char buf[128];
    for (unsigned int i = 0; i < 4; ++i) {
        for (int j = 0; j < 2; ++j) {
            snprintf(buf, sizeof(buf), "%s/%s.%d", dir, names[i], j);
            unlink(buf);
        }
    }
}
int main(void) {
    const char *dirs[] = {"ms0:", "ms0:/seplugins", ROOT, "ms0:/ISO", ALPHA,
        RPG, "ms0:/PSP", "ms0:/PSP/GAME", ALT, GAME};
    char tmp[] = "/tmp/recent-sort-worker-XXXXXX";
    char paths[11][64];
    RsOptions options;
    RsInventory inventory;
    RsRecentState recent;
    unsigned int writes;
    assert(mkdtemp(tmp) && !chdir(tmp));
    for (unsigned int i = 0; i < sizeof(dirs)/sizeof(*dirs); ++i) assert(!mkdir(dirs[i], 0700));
    mock_psp_reset();
    for (int i = 0; i < 11; ++i) {
        snprintf(paths[i], sizeof(paths[i]), RPG "/%02d.iso", i);
        put(paths[i], "");
    }
    put(ALPHA "/one.iso", "");
    put(GAME "/EBOOT.PBP", "");
    uint64_t a = tick(ALPHA, 0), b = tick(RPG, 0), c = tick(ALT, 0);
    uint64_t game = tick(GAME, 0), iso = tick(ISO, 1);
    assert(!rs_read_options(ROOT, &options) && options.recent_count == 3 && !options.sort_folders);
    held = PSP_CTRL_RTRIGGER;
    xmb();
    assert(!mock_psp_chstat_count());
    held = 0;
    xmb();
    assert(!rs_store_load_inventory(ROOT, &inventory));
    assert(inventory.item_count == 13 && inventory.category_count == 2);
    assert(tick(ALPHA, 0) == a && tick(RPG, 0) == b && tick(ALT, 0) == c);
    launch(ISO);
    assert(pending());
    writes = mock_psp_chstat_count();
    mock_fail_write = "/recent.";
    xmb();
    assert(pending() && mock_psp_chstat_count() == writes);
    mock_fail_write = NULL;
    put(ROOT "/DISABLE.TXT", "");
    xmb();
    assert(pending() && !unlink(ROOT "/DISABLE.TXT"));
    const char *bad[] = {"recent_count=-1", "recent_count=11", "sort_folders=2",
        "recent_count=4\nRECENT_COUNT=1", "wrong=1", "recent_count=3oops"};
    for (unsigned int i = 0; i < sizeof(bad)/sizeof(*bad); ++i) {
        put(CFG, bad[i]);
        xmb();
        assert(pending() && mock_psp_chstat_count() == writes);
    }
    char longfile[514];
    memset(longfile, ' ', sizeof(longfile));
    longfile[513] = 0;
    put(CFG, longfile);
    assert(rs_read_options(ROOT, &options) < 0);
    put(CFG, "\xef\xbb\xbf# test\r\nRecent_Count = 10 ; high\r\nsort_folders = 1\r\n");
    mock_fail_write = "/folders.";
    xmb();
    assert(pending() && tick(RPG, 0) == b && tick(ALT, 0) == c);
    mock_fail_write = NULL;
    xmb();
    assert(!pending() && tick(RPG, 0) > tick(ALPHA, 0) && tick(RPG, 0) == tick(ALT, 0));
    put(ROOT "/folders.0", "torn");
    xmb();
    assert(tick(RPG, 0) == tick(ALT, 0));
    for (int i = 0; i < 11; ++i) {
        launch(paths[i]);
        xmb();
    }
    assert(!rs_store_load_matching(ROOT, &inventory, &recent));
    for (int i = 0; i < 10; ++i) {
        assert(recent.categories[1].recent[i] == 11-i);
        assert(tick(paths[10-i], 1) > tick(paths[9-i], 1));
    }
    writes = mock_psp_chstat_count();
    xmb();
    assert(mock_psp_chstat_count() == writes);
    /* A failed inventory update must leave the preceding history readable. */
    put(ALPHA "/two.iso", "");
    mock_fail_write = "/inventory.";
    xmb();
    assert(mock_psp_chstat_count() == writes);
    assert(!rs_store_load_matching(ROOT, &inventory, &recent));
    assert(recent.categories[1].recent[0] == 11);
    mock_fail_write = NULL;
    xmb();
    assert(!rs_store_load_inventory(ROOT, &inventory) && inventory.item_count == 14);
    assert(!rs_store_load_matching(ROOT, &inventory, &recent));
    assert(recent.categories[1].recent[0] == 12);
    assert(!unlink(ALPHA "/two.iso"));
    xmb();
    launch(ALPHA "/one.iso");
    xmb();
    assert(tick(ALPHA, 0) > tick(RPG, 0));
    launch(ISO);
    xmb();
    assert(tick(RPG, 0) > tick(ALPHA, 0));
    put(CFG, "recent_count=1\nsort_folders=1");
    mock_fail_path = ISO;
    xmb();
    mock_fail_path = NULL;
    xmb();
    assert(tick(ISO, 1) > tick(paths[0], 1) && tick(paths[0], 1) > tick(paths[10], 1));
    mock_init_file = GAME "/EBOOT.PBP";
    run(PSP_INIT_KEYCONFIG_POPS);
    xmb();
    assert(tick(GAME, 0) > tick(ISO, 1));
    put(CFG, "recent_count=0\nsort_folders=1");
    xmb();
    assert(tick(paths[0], 1) > tick(ISO, 1) && tick(ALPHA, 0) > tick(RPG, 0));
    assert(!unlink(CFG));
    mock_fail_path = ALT;
    xmb();
    mock_fail_path = NULL;
    xmb();
    assert(tick(RPG, 0) == b && tick(ALT, 0) == c && tick(ALPHA, 0) == a);
    put(CFG, "sort_folders=1");
    xmb();
    assert(tick(RPG, 0) != b);
    /* Restore must still work when one folder slot has been torn. */
    put(ROOT "/folders.0", "torn");
    put(ROOT "/RESTORE.TXT", "");
    put(CFG, "invalid");
    xmb();
    assert(tick(RPG, 0) == b && tick(ALT, 0) == c && tick(ALPHA, 0) == a);
    assert(tick(ISO, 1) == iso && tick(GAME, 0) == game);
    assert(!unlink(ROOT "/RESTORE.TXT") && !unlink(CFG));
    put(ROOT "/inventory.0", "torn");
    put(ROOT "/inventory.1", "torn");
    writes = mock_psp_chstat_count();
    xmb();
    assert(mock_psp_chstat_count() == writes);
    assert(rs_store_load_inventory(ROOT, &inventory) == -2);
    cleanup(ROOT);
    unlink(ROOT "/RecentSort.log");
    for (int i = 0; i < 11; ++i) unlink(paths[i]);
    unlink(ALPHA "/one.iso");
    unlink(GAME "/EBOOT.PBP");
    for (size_t i = sizeof(dirs)/sizeof(*dirs); i; --i) assert(!rmdir(dirs[i-1]));
    assert(!chdir("/") && !rmdir(tmp));
    puts("recent_sort_worker: all tests passed");
    return 0;
}
