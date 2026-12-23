#define _GNU_SOURCE
#define RS_HOST_TEST
#include "../src/recent_sort_plugin.c"
#include "mock_psp.h"
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define EF "ef0:/seplugins/RecentSort"
#define MS "ms0:/seplugins/RecentSort"
#define EF_INI EF "/RecentSort.ini"
#define MS_INI MS "/RecentSort.ini"
#define EF_TITLE "ef0:/ISO/cat_beta/z.iso"
#define MS_TITLE "ms0:/ISO/cat_beta/y.iso"
#define CARD EF "/card"
#define INTERNAL MS "/internal"
#define TEST_INI "recent_count=10\nsort_folders=1\n"
#define OFF_INI "recent_count=0\nsort_folders=0\n"
extern const char *mock_write_root, *mock_fail_write;

static void put(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}

static int exists(const char *path) { return !access(path, F_OK); }

static void check_text(const char *path, const char *expected) {
    char buf[128] = {0};
    FILE *f = fopen(path, "rb");
    assert(f && fread(buf, 1, sizeof(buf), f) == strlen(expected));
    assert(!strcmp(buf, expected) && !fclose(f));
}

static void run(int internal, int key) {
    char *arg = internal ? "EF0:/seplugins/RecentSort/RecentSortEF0.prx" :
                           "ms0:/seplugins/RecentSort/RecentSortMS0.prx";
    mode = key;
    mock_init_file = NULL;
    mock_umd_file = internal ? EF_TITLE : MS_TITLE;
    assert(!module_start(strlen(arg) + 1, arg));
    assert(!blocks[0] && !blocks[1]);
    assert(!strcmp(g_device, internal ? "ef0:" : "ms0:"));
    if (mock_write_root) assert(!strcmp(g_data_root, mock_write_root));
}

static int pending(const char *root) {
    RsLaunchRecord record;
    assert(!rs_store_load_launch(root, &record));
    return record.pending;
}

static uint64_t stamp(const char *path, int iso) {
    uint64_t t;
    assert(!mock_psp_get_tick(path, iso, &t));
    return t;
}

static void verify_volume(const char *root, const char *device, const char *title) {
    RsInventory inventory;
    RsRecentState history;
    assert(!rs_store_load_inventory(root, &inventory));
    assert(rs_inventory_owned(&inventory, device));
    assert(!rs_store_load_matching(root, &inventory, &history));
    int item = rs_find_inventory_item(&inventory, title, RS_ITEM_ISO);
    assert(item >= 0);
    int cat = inventory.items[item].category_index;
    assert(history.categories[cat].recent[0] == item);
    assert(stamp(title, 1) == inventory.categories[cat].anchor_tick + 10 * rtc_step_tick());
}

static void clear_fixture_dir(const char *path) {
    DIR *dir = opendir(path);
    struct dirent *entry;
    if (!dir) return;
    while ((entry = readdir(dir))) {
        char file[128];
        if (entry->d_name[0] == '.') continue;
        int n = snprintf(file, sizeof(file), "%s/%s", path, entry->d_name);
        assert(n > 0 && n < (int)sizeof(file));
        assert(!unlink(file));
    }
    assert(!closedir(dir) && !rmdir(path));
}

static const char *dirs[] = {"ms0:", "ms0:/seplugins", MS, "ms0:/ISO",
    "ms0:/ISO/cat_alpha", "ms0:/ISO/cat_beta", "ef0:", "ef0:/seplugins",
    EF, "ef0:/ISO", "ef0:/ISO/cat_alpha", "ef0:/ISO/cat_beta"};
static void setup(int both) {
    mock_psp_reset();
    mock_write_root = NULL;
    mock_model = 4;
    for (unsigned i = 0; i < (both ? 12U : 6U); ++i) assert(!mkdir(dirs[i], 0700));
    put(MS_TITLE, "");
    put("ms0:/ISO/cat_alpha/a.iso", "");
    put("ms0:/ISO/cat_beta/a.iso", "");
    if (both) {
        put(EF_TITLE, "");
        put("ef0:/ISO/cat_alpha/a.iso", "");
        put("ef0:/ISO/cat_beta/a.iso", "");
    }
}
static void cleanup(void) {
    mock_write_root = NULL;
    clear_fixture_dir(CARD);
    clear_fixture_dir(INTERNAL);
    for (unsigned i = 12; i; --i) clear_fixture_dir(dirs[i-1]);
}

static void selection(int ef, int ms, int card_first) {
    setup(1);
    const char *internal = ef || !ms ? EF : INTERNAL;
    const char *card = ef || !ms ? CARD : MS;
    mock_write_root = ef || !ms ? EF : MS;
    if (ef) put(EF_INI, TEST_INI);
    if (ms) put(MS_INI, ef ? OFF_INI : TEST_INI);
    uint64_t ef_original = stamp("ef0:/ISO/cat_beta", 0);
    uint64_t ms_original = stamp("ms0:/ISO/cat_beta", 0);
    run(!card_first, PSP_INIT_KEYCONFIG_VSH);
    run(card_first, PSP_INIT_KEYCONFIG_VSH);
    run(1, PSP_INIT_KEYCONFIG_GAME);
    run(0, PSP_INIT_KEYCONFIG_POPS);
    assert(pending(internal) && pending(card));
    /* Neither Go volume should skip its full scan, even with the new default. */
    unsigned int reads = mock_psp_dread_count();
    run(0, PSP_INIT_KEYCONFIG_VSH);
    assert(mock_psp_dread_count() > reads);
    assert(!pending(card) && pending(internal));
    reads = mock_psp_dread_count();
    run(1, PSP_INIT_KEYCONFIG_VSH);
    assert(mock_psp_dread_count() > reads);
    assert(!pending(internal));
    assert(rs_path_status(internal, "RecentSort.log") == 1);
    assert(rs_path_status(card, "RecentSort.log") == 1);
    if (ef || ms) {
        verify_volume(internal, "ef0:", EF_TITLE);
        verify_volume(card, "ms0:", MS_TITLE);
        assert(stamp("ms0:/ISO/cat_beta", 0) > stamp("ms0:/ISO/cat_alpha", 0));
        assert(stamp("ef0:/ISO/cat_beta", 0) > stamp("ef0:/ISO/cat_alpha", 0));
        if (ef) check_text(EF_INI, TEST_INI);
        if (ms) check_text(MS_INI, ef ? OFF_INI : TEST_INI);
        put(ef ? EF_INI : MS_INI, OFF_INI);
        run(0, PSP_INIT_KEYCONFIG_VSH);
        assert(stamp("ms0:/ISO/cat_beta", 0) == ms_original);
        assert(stamp("ef0:/ISO/cat_beta", 0) != ef_original);
        run(1, PSP_INIT_KEYCONFIG_VSH);
        assert(stamp("ef0:/ISO/cat_beta", 0) == ef_original);
    }
    assert(exists(EF_INI) == ef && exists(MS_INI) == ms);
    cleanup();
}

static void migration(int internal) {
    setup(1);
    const char *source = internal ? EF : MS;
    const char *dest = internal ? INTERNAL : CARD;
    const char *ini = internal ? EF_INI : MS_INI;
    const char *title = internal ? EF_TITLE : MS_TITLE;
    uint64_t original = stamp(title, 1);
    /* Seed a real flat journal and a pending launch on the losing volume. */
    put(ini, TEST_INI);
    run(internal, PSP_INIT_KEYCONFIG_VSH);
    run(internal, PSP_INIT_KEYCONFIG_GAME);
    assert(pending(source));
    assert(!unlink(ini));
    put(internal ? EF "/DISABLE.TXT" : MS "/DISABLE.TXT", "saved off");
    put(internal ? MS_INI : EF_INI, TEST_INI);
    mock_write_root = internal ? MS : EF;
    unsigned int writes = mock_psp_chstat_count();
    mock_fail_write = "/inventory.";
    run(internal, PSP_INIT_KEYCONFIG_VSH);
    assert(mock_psp_chstat_count() == writes && !rs_path_status(dest, "adopted.v1"));
    mock_fail_write = NULL;
    run(internal, PSP_INIT_KEYCONFIG_VSH);
    assert(mock_psp_chstat_count() == writes && pending(source) && pending(dest));
    check_text(internal ? INTERNAL "/DISABLE.TXT" : CARD "/DISABLE.TXT", "saved off");
    assert(!unlink(internal ? INTERNAL "/DISABLE.TXT" : CARD "/DISABLE.TXT"));
    run(internal, PSP_INIT_KEYCONFIG_VSH);
    assert(!pending(dest) && pending(source));
    verify_volume(dest, internal ? "ef0:" : "ms0:", title);
    put(internal ? INTERNAL "/RESTORE.TXT" : CARD "/RESTORE.TXT", "");
    run(internal, PSP_INIT_KEYCONFIG_VSH);
    assert(stamp(title, 1) == original);
    check_text(internal ? EF "/DISABLE.TXT" : MS "/DISABLE.TXT", "saved off");
    cleanup();
}

extern int mock_block_io;
static void allow_journal(unsigned int us) {
    assert(mock_block_io && us == 2000000U);
    mock_block_io = 0;
}

/* Return from module_start before scheduling the worker, then invalidate
 * both loader buffers. No file call is allowed before the worker wait. */
static void launch_timing(void) {
    char arg[] = MS "/RecentSortMS0.prx";
    char title[] = MS_TITLE;
    setup(1);
    put(EF_INI, TEST_INI);
    mock_write_root = EF;
    run(0, PSP_INIT_KEYCONFIG_VSH);
    mode = PSP_INIT_KEYCONFIG_GAME;
    mock_umd_file = title;
    mock_defer_thread = mock_block_io = 1;
    worker = NULL;
    assert(!module_start(sizeof(arg), arg) && worker);
    memset(arg, 0, sizeof(arg));
    memset(title, 0, sizeof(title));
    mock_delay_hook = allow_journal;
    assert(!worker(0, NULL) && !mock_block_io);
    mock_defer_thread = 0;
    mock_delay_hook = NULL;
    mock_umd_file = NULL;
    assert(pending(CARD));
    run(0, PSP_INIT_KEYCONFIG_VSH);
    verify_volume(CARD, "ms0:", MS_TITLE);
    cleanup();
    puts("Go GAME deferred I/O and early launch capture passed");
}

int main(void) {
    char tmp[] = "/tmp/recent-sort-go-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    for (int mask = 0; mask < 4; ++mask)
        for (int first = 0; first < 2; ++first)
            selection(mask & 1, !!(mask & 2), first);
    launch_timing();
    migration(0);
    migration(1);

    setup(1);
    put(EF_INI, "recent_count=11");
    put(MS_INI, TEST_INI);
    mock_write_root = EF;
    run(1, PSP_INIT_KEYCONFIG_GAME);
    run(0, PSP_INIT_KEYCONFIG_GAME);
    run(0, PSP_INIT_KEYCONFIG_VSH);
    run(1, PSP_INIT_KEYCONFIG_VSH);
    assert(pending(EF) && pending(CARD) && !mock_psp_chstat_count());
    cleanup();

    setup(1);
    put(EF_INI, TEST_INI);
    assert(!mkdir(CARD, 0700));
    put(CARD "/recent.1", "conflict");
    put(MS "/recent.1", "legacy");
    mock_write_root = EF;
    run(0, PSP_INIT_KEYCONFIG_VSH);
    check_text(CARD "/recent.1", "conflict");
    check_text(MS "/recent.1", "legacy");
    assert(!exists(CARD "/adopted.v1") && !mock_psp_chstat_count());
    cleanup();

    /* A moved INI must not activate outdated flat files on either side. */
    setup(1);
    put(MS_INI, TEST_INI);
    mock_write_root = MS;
    run(1, PSP_INIT_KEYCONFIG_VSH);
    run(1, PSP_INIT_KEYCONFIG_GAME);
    assert(pending(INTERNAL));
    put(EF_INI, OFF_INI);
    mock_write_root = EF;
    unsigned int writes = mock_psp_chstat_count();
    run(0, PSP_INIT_KEYCONFIG_VSH);
    run(1, PSP_INIT_KEYCONFIG_VSH);
    assert(!exists(CARD) && !exists(EF "/RecentSort.log"));
    assert(pending(INTERNAL) && mock_psp_chstat_count() == writes);
    assert(!unlink(EF_INI));
    mock_write_root = MS;
    run(1, PSP_INIT_KEYCONFIG_VSH);
    assert(!pending(INTERNAL));
    cleanup();

    setup(1);
    assert(!rename("ms0:", "absent"));
    put(EF_INI, TEST_INI);
    mock_write_root = EF;
    run(1, PSP_INIT_KEYCONFIG_VSH);
    run(1, PSP_INIT_KEYCONFIG_GAME);
    run(1, PSP_INIT_KEYCONFIG_VSH);
    verify_volume(EF, "ef0:", EF_TITLE);
    assert(!rename("absent", "ms0:"));
    cleanup();

    /* Non-Go MS0 installs ignore even a visible EF0 config. */
    setup(1);
    put(EF_INI, OFF_INI);
    put(MS_INI, TEST_INI);
    mock_model = 2;
    mock_write_root = MS;
    run(0, PSP_INIT_KEYCONFIG_VSH);
    run(0, PSP_INIT_KEYCONFIG_GAME);
    run(0, PSP_INIT_KEYCONFIG_VSH);
    verify_volume(MS, "ms0:", MS_TITLE);
    assert(!exists(CARD) && !exists(EF "/RecentSort.log"));
    cleanup();

    setup(0);
    put(MS_INI, TEST_INI);
    mock_write_root = MS;
    run(0, PSP_INIT_KEYCONFIG_VSH);
    run(0, PSP_INIT_KEYCONFIG_GAME);
    run(0, PSP_INIT_KEYCONFIG_VSH);
    verify_volume(MS, "ms0:", MS_TITLE);
    mock_model = 2;
    put(MS_INI, OFF_INI);
    run(0, PSP_INIT_KEYCONFIG_VSH);
    assert(stamp(MS_TITLE, 1) < stamp("ms0:/ISO/cat_beta/a.iso", 1));
    cleanup();
    assert(!chdir("/") && !rmdir(tmp));
    puts("recent_sort_go: shared storage, preservation and isolation passed");
    return 0;
}
