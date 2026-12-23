#include "recent_sort_core.h"
#include "recent_sort_inventory.h"
#include "recent_sort_state.h"

#ifdef RS_HOST_TEST
#include "mock_kernel.h"
#else
#include <kubridge.h>
#include <pspctrl.h>
#include <pspinit.h>
#include <pspiofilemgr.h>
#include <pspkernel.h>
#include <pspmodulemgr.h>
#include <psprtc.h>
#include <pspsdk.h>
#include <pspsysmem.h>
#include <systemctrl.h>
#include <systemctrl_se.h>
#endif

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define RS_MODULE_NAME "RecentSort"
PSP_MODULE_INFO(RS_MODULE_NAME, 0x1000, 1, 0);

#define RS_WORKER_PRIORITY 0x20
#define RS_VSH_STACK_SIZE 0x5000
#define RS_GAME_STACK_SIZE 0x1800
#define RS_VSH_SCAN_DELAY_US (5U * 1000U * 1000U)
#define RS_LAUNCH_RETRY_DELAY_US (250U * 1000U)
#define RS_LAUNCH_RETRIES 20U
#define RS_PSP_GO_MODEL 4
#define RS_PLUGIN_DIR "/seplugins/RecentSort"
#define RS_VERSION "0.4.0-rc6"
#define RS_GO_GAME_SETTLE_US 2000000U
#define RS_LOG_NAME "RecentSort.log"
#define RS_LOG_LINE_MAX 384U
#define RS_LOG_MAX_BYTES (64U * 1024U)
#define RS_PAUSE_CLEAR 0
#define RS_PAUSE_ACTIVE 1
#define RS_PAUSE_PROBE_FAILED 2

static const char *g_device;
static const char *g_data_root;
static const char *g_legacy_root;
static char g_state_root[64];
static RsRecentState g_recent;
static int g_psp_model;
static char g_launch_path[RS_PATH_MAX];
static uint8_t g_launch_kind;
static int g_launch_valid;
static int g_logging_enabled;
static int g_defer_game_io;

static void log_append_char(char *out, size_t size, size_t *used,
                            char value) {
    if (*used + 1U < size) {
        out[(*used)++] = value;
        out[*used] = 0;
    }
}

static void log_append_text(char *out, size_t size, size_t *used,
                            const char *value) {
    const char *cursor = value != NULL ? value : "(null)";
    while (*cursor != 0) {
        log_append_char(out, size, used, *cursor++);
    }
}

static void log_append_unsigned(char *out, size_t size, size_t *used,
                                unsigned int value) {
    char reversed[16];
    unsigned int digits = 0;
    do {
        reversed[digits++] = (char)('0' + value % 10U);
        value /= 10U;
    } while (value != 0U && digits < sizeof(reversed));
    while (digits != 0U) {
        log_append_char(out, size, used, reversed[--digits]);
    }
}

static void log_append_signed(char *out, size_t size, size_t *used,
                              int value) {
    unsigned int magnitude;
    if (value < 0) {
        log_append_char(out, size, used, '-');
        magnitude = 0U - (unsigned int)value;
    } else {
        magnitude = (unsigned int)value;
    }
    log_append_unsigned(out, size, used, magnitude);
}

static void log_format(char *out, size_t size, size_t *used,
                       const char *format, va_list arguments) {
    while (*format != 0) {
        if (*format != '%') {
            log_append_char(out, size, used, *format++);
            continue;
        }
        ++format;
        if (*format == 's') {
            log_append_text(out, size, used, va_arg(arguments, const char *));
        } else if (*format == 'd') {
            log_append_signed(out, size, used, va_arg(arguments, int));
        } else if (*format == 'u') {
            log_append_unsigned(out, size, used,
                                va_arg(arguments, unsigned int));
        } else if (*format == '%') {
            log_append_char(out, size, used, '%');
        } else {
            log_append_char(out, size, used, '%');
            if (*format != 0) {
                log_append_char(out, size, used, *format);
            }
        }
        if (*format != 0) {
            ++format;
        }
    }
}

static void log_event(const char *format, ...) {
    char path[RS_PATH_MAX + 32U];
    char line[RS_LOG_LINE_MAX];
    ScePspDateTime now;
    SceIoStat stat;
    SceUID fd;
    int open_flags;
    int prefix_length;
    size_t used;
    va_list arguments;

    if (!g_logging_enabled) {
        return;
    }
    snprintf(path, sizeof(path), "%s/%s", g_state_root, RS_LOG_NAME);
    memset(&now, 0, sizeof(now));
    if (sceRtcGetCurrentClockLocalTime(&now) >= 0) {
        prefix_length = snprintf(
            line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u | ",
            (unsigned int)now.year, (unsigned int)now.month,
            (unsigned int)now.day, (unsigned int)now.hour,
            (unsigned int)now.minute, (unsigned int)now.second);
    } else {
        prefix_length = snprintf(line, sizeof(line), "RTC unavailable | ");
    }
    if (prefix_length < 0) {
        return;
    }
    if ((size_t)prefix_length >= sizeof(line)) {
        prefix_length = (int)sizeof(line) - 1;
    }

    va_start(arguments, format);
    used = (size_t)prefix_length;
    log_format(line, sizeof(line), &used, format, arguments);
    va_end(arguments);

    if (used < sizeof(line) - 1U) {
        line[used++] = '\n';
        line[used] = 0;
    } else {
        line[sizeof(line) - 2U] = '\n';
        line[sizeof(line) - 1U] = 0;
        used = sizeof(line) - 1U;
    }

    open_flags = PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND;
    memset(&stat, 0, sizeof(stat));
    if (sceIoGetstat(path, &stat) >= 0 &&
        stat.st_size >= RS_LOG_MAX_BYTES) {
        open_flags = PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC;
    }
    fd = sceIoOpen(path, open_flags, 0666);
    if (fd >= 0) {
        (void)sceIoWrite(fd, line, (unsigned int)used);
        sceIoClose(fd);
    }
}

static int file_exists(const char *path) {
    SceIoStat stat;
    memset(&stat, 0, sizeof(stat));
    return sceIoGetstat(path, &stat) >= 0;
}

static int directory_available(const char *path) {
    SceUID fd = sceIoDopen(path);
    if (fd < 0) {
        return 0;
    }
    sceIoDclose(fd);
    return 1;
}

static int root_marker_exists(const char *name) {
    char path[RS_PATH_MAX + 32U];
    snprintf(path, sizeof(path), "%s/%s", g_state_root, name);
    return file_exists(path);
}

/* PRO can rewrite aligned "ms0" literals in an EF0-loaded plugin. Assemble
 * the card root at runtime so both copies probe the actual same two paths. */
static char card_root[48];
static const char internal_root[] = "ef0:" RS_PLUGIN_DIR;

/* Only inspect the loader-owned bytes during module_start. The PRX path
 * and the CFW launch buffers can disappear before the worker runs. */
static int select_volume(SceSize args, const void *argp) {
    const char *path = argp;
    int go = g_psp_model == RS_PSP_GO_MODEL;
    int internal = 0;

    if (path && args >= 5 && path[2] == '0' && path[3] == ':' &&
        (path[4] == '/' || path[4] == '\\')) {
        internal = (path[0] == 'e' || path[0] == 'E') &&
                   (path[1] == 'f' || path[1] == 'F');
        if (go && !internal && !((path[0] == 'm' || path[0] == 'M') &&
                                 (path[1] == 's' || path[1] == 'S'))) return -1;
    } else if (go) {
        /* Guessing the loader volume could change the wrong library. */
        return -1;
    }
    snprintf(card_root, sizeof(card_root), "%s0:" RS_PLUGIN_DIR, "ms");
    g_device = internal ? "ef0:" : "ms0:";
    return 0;
}

static int prepare_storage(int vsh) {
    int internal = g_device[0] == 'e';
    int go = g_psp_model == RS_PSP_GO_MODEL;
    const char *local = internal ? internal_root : card_root;
    const char *volume = internal ? "internal" : "card";
    g_legacy_root = NULL;
    g_data_root = local;
    if (go) {
        int ef = rs_path_status(internal_root, "RecentSort.ini");
        int ms = ef == 0 ? rs_path_status(card_root, "RecentSort.ini") : 0;
        if (ef < 0 || (ms < 0 && directory_available(card_root))) return -1;
        g_data_root = ef || (ms <= 0 && directory_available(internal_root)) ?
                      internal_root : card_root;
        /* If a previous consolidation points the other way, stop BOTH
         * workers. Otherwise they could fork history or reuse stale Off
         * markers, even after the original INI is put back. */
        const int use_ef = g_data_root == internal_root;
        const char *prior = use_ef ? card_root : internal_root;
        if (directory_available(prior) &&
            rs_path_status(prior, use_ef ? "internal/adopted.v1" :
                                           "card/adopted.v1") != 0) return -1;
    }
    if (g_data_root == local) {
        snprintf(g_state_root, sizeof(g_state_root), "%s", local);
        return rs_store_ensure_directory(g_state_root);
    }
    snprintf(g_state_root, sizeof(g_state_root), "%s/%s", g_data_root, volume);
    if (rs_store_ensure_directory(g_state_root) < 0) return -1;
    g_legacy_root = local;
    return vsh ? 0 : rs_adopt_state(local, g_state_root, 0);
}

static int safe_mode_requested(void) {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    return sceCtrlPeekBufferPositive(&pad, 1) > 0 &&
           (pad.Buttons & PSP_CTRL_RTRIGGER) != 0;
}

static int go_pause_status(void) {
    unsigned char storage[512U + 64U];
    unsigned char *aligned;
    uintptr_t address;
    unsigned int old_k1;
    int old_level;
    SceUID fd;
    int read_result;
    unsigned int offset;

    if (g_psp_model != RS_PSP_GO_MODEL) {
        return RS_PAUSE_CLEAR;
    }

    address = ((uintptr_t)storage + 63U) & ~(uintptr_t)63U;
    aligned = (unsigned char *)address;
    memset(aligned, 0, 512U);

    old_k1 = pspSdkSetK1(0);
    old_level = sctrlKernelSetUserLevel(8);
    fd = sceIoOpen("eflash0a:__hibernation",
                   PSP_O_RDWR | 0x04000000, 0777);
    if (fd < 0) {
        sctrlKernelSetUserLevel(old_level);
        pspSdkSetK1(old_k1);
        log_event("Pause Game probe OPEN FAILED: %d", (int)fd);
        return RS_PAUSE_PROBE_FAILED;
    }

    /* The special device requires RDWR to open; this plugin only reads it. */
    read_result = sceIoRead(fd, aligned, 512U);
    sceIoClose(fd);
    sctrlKernelSetUserLevel(old_level);
    pspSdkSetK1(old_k1);
    if (read_result != 512) {
        log_event("Pause Game probe READ FAILED: %d", read_result);
        return RS_PAUSE_PROBE_FAILED;
    }

    for (offset = 0x38U; offset < 512U; ++offset) {
        if (aligned[offset] != 0) {
            log_event("Pause Game image is active");
            return RS_PAUSE_ACTIVE;
        }
    }
    log_event("Pause Game probe clear");
    return RS_PAUSE_CLEAR;
}

static int pause_writes_blocked(void) {
    int status = go_pause_status();
    if (status == RS_PAUSE_CLEAR) {
        return 0;
    }
    if (root_marker_exists("STRICT_PAUSE_GUARD.TXT")) {
        log_event("STRICT_PAUSE_GUARD.TXT: timestamp writes blocked");
        return 1;
    }
    if (status == RS_PAUSE_ACTIVE) {
        log_event("WARNING: proceeding with timestamp-only sorting while "
                  "Pause Game is active");
    } else {
        log_event("WARNING: proceeding despite unavailable Pause Game probe");
    }
    return 0;
}

static uint64_t rtc_step_tick(void) {
    return (uint64_t)sceRtcGetTickResolution() * 10U;
}

/* The history is the durable target. Reconcile from it once per VSH pass,
 * including after a torn launch consumption or a partially applied order. */
static void reconcile(const RsInventory *inventory, const RsOptions *options,
                      void *scratch, uint64_t step) {
    RsLaunchRecord launch;
    int category = -1;
    int result;
    int pending = rs_store_load_launch(g_state_root, &launch) == 0 &&
                  launch.pending && !strncmp(launch.path, g_device, 4);
    if (pending) {
        int item = rs_find_inventory_item(inventory, launch.path, launch.kind);
        if (item >= 0) {
            unsigned int keep = options->recent_count < RS_DEFAULT_COUNT ?
                RS_DEFAULT_COUNT : options->recent_count;
            category = inventory->items[item].category_index;
            result = rs_queue_launch(inventory, &g_recent,
                inventory->items[item].path, launch.kind, keep);
            if (result < 0) return;
            if (result > 0) {
                ++g_recent.generation;
                if (rs_store_write_recent(g_state_root, &g_recent) < 0) {
                    log_event("ABORT: history write failed, launch retained");
                    return;
                }
            }
        } else {
            log_event("Pending path retained: unmatched %s", launch.path);
        }
    }

    result = rs_update_folders(g_state_root, g_device,
        options->sort_folders ? inventory : NULL, category, step,
        options->recent_count, scratch);
    if (result < 0) log_event("Category folder update failed: %d", result);
    if (category >= 0 && (!result || !options->sort_folders)) {
        result = rs_store_consume_launch(g_state_root, &launch);
        log_event("Pending launch accepted: consume=%d path=%s", result, launch.path);
    }
    result = rs_repair_all_timestamps(inventory, &g_recent, step, options->recent_count);
    log_event("Timestamp repair complete: result=%d", result);
}

/* Fast MS0 return. Use the already matched journal pair before the regular
 * five-second wait. Never enumerate GAME or ISO on a successful return.
 * A zero result selects the ordinary scan. After any commit attempt, stop
 * this pass on error and leave the launch available for recovery. */
static int early_return(const RsInventory *inventory, const RsOptions *options,
                        uint64_t step, RsRecentState *next) {
    RsLaunchRecord launch;
    RsRecentCategory before;
    unsigned int keep, category;
    int item, changed, result;
    SceUID block;
    void *scratch;

    if (g_psp_model == RS_PSP_GO_MODEL || strcmp(g_device, "ms0:") ||
        !options->fast_return || !options->recent_count ||
        rs_store_load_launch(g_state_root, &launch) != 0 || !launch.pending ||
        strncmp(launch.path, g_device, 4)) return 0;
    /* No alias resolution here. Unknown or renamed launches need a fresh scan. */
    item = rs_find_inventory_item(inventory, launch.path, 0);
    if (item < 0 || inventory->items[item].kind != launch.kind) return 0;
    category = inventory->items[item].category_index;
    if (category >= g_recent.category_count ||
        strncmp(inventory->categories[category].name, "cat_", 4)) return 0;
    keep = options->recent_count < RS_DEFAULT_COUNT ?
        RS_DEFAULT_COUNT : options->recent_count;
    before = g_recent.categories[category];
    rs_restore_prior_queue(g_state_root, inventory, &g_recent, (uint16_t)item,
                           keep, &before);
    if (!rs_inventory_devices_available(inventory) ||
        !rs_return_targets_present(inventory, &before, (uint16_t)item)) return 0;

    *next = g_recent;
    changed = rs_queue_launch(inventory, next, launch.path, launch.kind, keep);
    if (changed < 0 || !rs_recent_matches(next, inventory)) return 0;

    /* Reuse the normal second-block budget for folder journal scratch. */
    block = sceKernelAllocPartitionMemory(PSP_MEMORY_PARTITION_USER,
              "RecentSortReturn", PSP_SMEM_Low, sizeof(RsInventory), NULL);
    if (block < 0) return 0;
    scratch = sceKernelGetBlockHeadAddr(block);
    if (!scratch || root_marker_exists("DISABLE.TXT") ||
        root_marker_exists("RESTORE.TXT") || pause_writes_blocked()) {
        sceKernelFreePartitionMemory(block);
        return 0;
    }

    result = 0;
    if (changed) {
        ++next->generation;
        result = rs_store_write_recent(g_state_root, next);
    }
    /* A null inventory restores any previous folder order when the user
     * turns off folder sorting, just like a regular startup. */
    if (!result)
        result = rs_update_folders(g_state_root, g_device,
            options->sort_folders ? inventory : NULL, (int)category,
            step, options->recent_count, scratch);
    if (!result)
        result = rs_repair_return_timestamps(inventory, next, &before,
                                              (uint16_t)item, step, options->recent_count);
    if (!result)
        result = rs_store_consume_launch(g_state_root, &launch);
    sceKernelFreePartitionMemory(block);
    log_event("Early return: result=%d category=%s changes=%d", result,
              inventory->categories[category].name, changed);
    return result ? -1 : 1;
}

static int vsh_worker(SceSize args, void *argp) {
    int have_inventory;
    int have_recent;
    int recent_loaded;
    SceUID inventory_block;
    SceUID scan_block;
    RsInventory *inventory;
    RsInventory *scanned;
    RsRecentState rebuilt_recent;
    RsOptions options;
    uint64_t step_tick = rtc_step_tick();
    int result;
    int inventory_load_result;
    int recent_load_result;
    int inventory_write_result;
    int recent_write_result;
    char iso_root[RS_PATH_MAX];
    char game_root[RS_PATH_MAX];
    const RsInventory *active_inventory = NULL;
    (void)args;
    (void)argp;

    if (g_legacy_root && rs_adopt_state(g_legacy_root, g_state_root, 1) < 0) {
        log_event("ABORT: inspect conflicting or unreadable records from %s", g_legacy_root);
        return 0;
    }
    log_event("VSH worker entered; inventory_bytes=%u",
              (unsigned int)sizeof(*inventory));
    result = rs_store_ensure_directory(g_state_root);
    if (result < 0) {
        log_event("ABORT: state directory unavailable: %d", result);
        return 0;
    }
    if (root_marker_exists("DISABLE.TXT")) {
        log_event("ABORT: DISABLE.TXT present");
        return 0;
    }

    inventory_block = sceKernelAllocPartitionMemory(
        PSP_MEMORY_PARTITION_USER, "RecentSortInventory", PSP_SMEM_Low,
        sizeof(*inventory), NULL);
    if (inventory_block < 0) {
        log_event("ABORT: inventory allocation failed: %d",
                  (int)inventory_block);
        return 0;
    }
    inventory = (RsInventory *)sceKernelGetBlockHeadAddr(inventory_block);
    if (inventory == NULL) {
        log_event("ABORT: inventory allocation returned NULL");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }

    inventory_load_result = rs_store_load_inventory(g_state_root, inventory);
    if (inventory_load_result < -1 ||
        (!inventory_load_result && !rs_inventory_owned(inventory, g_device))) {
        log_event("ABORT: unreadable or foreign inventory, preserve original journals");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    recent_load_result = rs_store_load_matching(g_state_root, inventory, &g_recent);
    if (recent_load_result < 0)
        recent_load_result = rs_store_load_recent(g_state_root, &g_recent);
    have_inventory = inventory_load_result == 0;
    recent_loaded = recent_load_result == 0;
    have_recent = have_inventory && recent_loaded &&
        rs_recent_matches(&g_recent, inventory);
    log_event("State load: inventory=%d recent=%d matched=%d",
              inventory_load_result, recent_load_result, have_recent);

    if (root_marker_exists("RESTORE.TXT")) {
        if (have_inventory && !pause_writes_blocked()) {
            result = rs_restore_original_timestamps(inventory);
            log_event("RESTORE.TXT: timestamp_restore=%d", result);
            result = rs_update_folders(g_state_root, g_device, NULL, -1,
                                       step_tick, 0, inventory);
            log_event("RESTORE.TXT: folder_restore=%d", result);
        } else {
            log_event("RESTORE.TXT: no valid inventory or strict pause guard");
        }
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }

    log_event("Config path: %s/RecentSort.ini", g_data_root);
    if (!step_tick || rs_read_options(g_data_root, &options) < 0 ||
        (!have_inventory && (recent_loaded || root_marker_exists("recent.0") ||
                             root_marker_exists("recent.1")))) {
        log_event("ABORT: check RecentSort.ini, clock or missing inventory");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    log_event("Options: recent_count=%u sort_folders=%d fast_return=%d",
              options.recent_count, options.sort_folders, options.fast_return);

    if (have_recent && early_return(inventory, &options, step_tick, &rebuilt_recent)) {
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }

    sceKernelDelayThread(RS_VSH_SCAN_DELAY_US);
    if (root_marker_exists("DISABLE.TXT")) {
        log_event("ABORT after delay: DISABLE.TXT present");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    if (root_marker_exists("RESTORE.TXT")) {
        log_event("ABORT after delay: RESTORE.TXT present");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    if (pause_writes_blocked()) {
        log_event("ABORT after delay: strict Pause Game safety guard");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    if (have_inventory && !rs_inventory_devices_available(inventory)) {
        log_event("ABORT: a previously inventoried storage device is missing");
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }

    snprintf(iso_root, sizeof(iso_root), "%s/ISO", g_device);
    snprintf(game_root, sizeof(game_root), "%s/PSP/GAME", g_device);
    log_event("Target roots: device=%s ISO=%d GAME=%d",
              g_device, directory_available(iso_root),
              directory_available(game_root));

    scan_block = sceKernelAllocPartitionMemory(
        PSP_MEMORY_PARTITION_USER, "RecentSortScan", PSP_SMEM_Low,
        sizeof(*scanned), NULL);
    if (scan_block < 0) {
        log_event("ABORT: scan allocation failed: %d", (int)scan_block);
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    scanned = (RsInventory *)sceKernelGetBlockHeadAddr(scan_block);
    if (scanned == NULL) {
        log_event("ABORT: scan allocation returned NULL");
        sceKernelFreePartitionMemory(scan_block);
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    result = rs_scan_inventory_device(scanned, g_device);
    if (result < 0) {
        log_event("ABORT: inventory scan failed: %d", result);
        sceKernelFreePartitionMemory(scan_block);
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    log_event("Scan complete: target=%s categories=%u titles=%u",
              g_device,
              (unsigned int)scanned->category_count,
              (unsigned int)scanned->item_count);

    if ((have_inventory && inventory->item_count && !scanned->item_count) ||
        root_marker_exists("DISABLE.TXT") || root_marker_exists("RESTORE.TXT")) {
        log_event("ABORT: empty replacement scan or stop marker");
        sceKernelFreePartitionMemory(scan_block);
        sceKernelFreePartitionMemory(inventory_block);
        return 0;
    }
    if (have_inventory && rs_inventory_same_items(scanned, inventory)) {
        log_event("Inventory unchanged");
        if (!have_recent) {
            uint32_t next_generation = recent_loaded ?
                g_recent.generation + 1U : 1U;
            rs_recent_clear(&g_recent, inventory);
            g_recent.generation = next_generation;
            result = rs_store_write_recent(g_state_root, &g_recent);
            log_event("Recent state initialized: write=%d", result);
            if (result == 0) {
                have_recent = 1;
            }
        }
        if (have_recent) {
            active_inventory = inventory;
        }
    } else {
        result = rs_prepare_inventory(scanned,
                                      have_inventory ? inventory : NULL,
                                      have_recent ? &g_recent : NULL,
                                      &rebuilt_recent, step_tick);
        if (result < 0) {
            log_event("ABORT: inventory preparation failed: %d", result);
            sceKernelFreePartitionMemory(scan_block);
            sceKernelFreePartitionMemory(inventory_block);
            return 0;
        }

        if (recent_loaded) rebuilt_recent.generation = g_recent.generation + 1U;
        /* Save remapped history first when replacing a known pair. A torn
         * inventory write then leaves the old matching pair recoverable.
         * First install must establish originals before creating history. */
        if (have_recent) {
            recent_write_result = rs_store_write_recent(g_state_root, &rebuilt_recent);
            inventory_write_result = recent_write_result == 0 ?
                rs_store_write_inventory(g_state_root, scanned) : -999;
        } else {
            inventory_write_result = rs_store_write_inventory(g_state_root, scanned);
            recent_write_result = inventory_write_result == 0 ?
                rs_store_write_recent(g_state_root, &rebuilt_recent) : -999;
        }
        log_event("New inventory commit: inventory=%d recent=%d",
                  inventory_write_result, recent_write_result);
        if (inventory_write_result == 0 && recent_write_result == 0) {
            memcpy(&g_recent, &rebuilt_recent, sizeof(g_recent));
            active_inventory = scanned;
        }
    }

    if (active_inventory != NULL && !root_marker_exists("DISABLE.TXT") &&
        !root_marker_exists("RESTORE.TXT")) {
        reconcile(active_inventory, &options,
                  active_inventory == scanned ? inventory : scanned, step_tick);
    }

    sceKernelFreePartitionMemory(scan_block);
    sceKernelFreePartitionMemory(inventory_block);
    log_event("VSH worker finished");
    return 0;
}

static int has_device_prefix(const char *path) {
    return path != NULL &&
           ((path[0] == 'm' || path[0] == 'M' ||
             path[0] == 'e' || path[0] == 'E') &&
            (path[1] == 's' || path[1] == 'S' ||
             path[1] == 'f' || path[1] == 'F') &&
            path[2] == '0' && path[3] == ':');
}

static int capture_launch_path_once(char out[RS_PATH_MAX], uint8_t *kind) {
    char init_file[RS_PATH_MAX];
    char umd_file[RS_PATH_MAX];
    const char *source;

    out[0] = 0;
    *kind = 0;
    memset(init_file, 0, sizeof(init_file));
    source = sceKernelInitFileName();
    if (source != NULL && strlen(source) < sizeof(init_file)) {
        char *slash;
        snprintf(init_file, sizeof(init_file), "%s", source);
        init_file[sizeof(init_file) - 1U] = 0;
        rs_normalize_path(init_file);
        slash = strrchr(init_file, '/');
        if (has_device_prefix(init_file) && slash != NULL &&
            slash > init_file + 4 &&
            strstr(init_file, "/psp/game/") != NULL &&
            (rs_ascii_casecmp(slash + 1, "eboot.pbp") == 0 ||
             rs_ascii_casecmp(slash + 1, "vboot.pbp") == 0 ||
             rs_ascii_casecmp(slash + 1, "fboot.pbp") == 0 ||
             rs_ascii_casecmp(slash + 1, "pboot.pbp") == 0 ||
             rs_ascii_casecmp(slash + 1, "param.pbp") == 0)) {
            *slash = 0;
            snprintf(out, RS_PATH_MAX, "%s", init_file);
            *kind = RS_ITEM_EBOOT_DIR;
            return 0;
        }
    }

    memset(umd_file, 0, sizeof(umd_file));
    source = sctrlSEGetUmdFile();
    if (source == NULL || strlen(source) >= sizeof(umd_file)) {
        return -1;
    }
    snprintf(umd_file, sizeof(umd_file), "%s", source);
    umd_file[sizeof(umd_file) - 1U] = 0;
    rs_normalize_path(umd_file);
    if (has_device_prefix(umd_file) &&
        (strncmp(umd_file + 4, "/iso/", 5) == 0)) {
        snprintf(out, RS_PATH_MAX, "%s", umd_file);
        *kind = RS_ITEM_ISO;
        return 0;
    }
    return -1;
}

static int start_storage(int key_config) {
    if (prepare_storage(key_config == PSP_INIT_KEYCONFIG_VSH) < 0) return -1;
    g_logging_enabled = key_config == PSP_INIT_KEYCONFIG_VSH ||
        root_marker_exists("GAME_LOGGING.TXT");
    log_event("=== %s %s module_start: model=%d target=%s root=%s ===",
              RS_MODULE_NAME, RS_VERSION, g_psp_model, g_device,
              g_state_root);
    if (g_logging_enabled)
        log_event("Storage probe: target=%d", rs_device_available(g_device));
    log_event("Key config=%d", key_config);
    return 0;
}

static int game_worker(SceSize args, void *argp) {
    RsLaunchRecord previous;
    RsLaunchRecord launch;
    unsigned int attempt;
    int result;
    (void)args;
    (void)argp;

    if (g_defer_game_io) {
        /* Let PRO finish loading the other plugins. Wait only in this
         * worker, never in the module loader or before launch capture. */
        sceKernelDelayThread(RS_GO_GAME_SETTLE_US);
        if (start_storage(PSP_INIT_KEYCONFIG_GAME) < 0) return 0;
    }
    if (root_marker_exists("DISABLE.TXT") ||
        root_marker_exists("RESTORE.TXT")) {
        log_event("GAME/POPS worker stopped by marker file");
        return 0;
    }
    for (attempt = 0; !g_launch_valid && attempt < RS_LAUNCH_RETRIES;
         ++attempt) {
        if (capture_launch_path_once(g_launch_path, &g_launch_kind) == 0) {
            g_launch_valid = 1;
            break;
        }
        sceKernelDelayThread(RS_LAUNCH_RETRY_DELAY_US);
    }
    if (!g_launch_valid) {
        log_event("GAME/POPS ABORT: launch path unresolved");
        return 0;
    }
    if (strncmp(g_launch_path, g_device, 4) != 0) {
        return 0;
    }

    rs_launch_clear(&previous);
    (void)rs_store_load_launch(g_state_root, &previous);
    rs_launch_clear(&launch);
    launch.generation = previous.generation + 1U;
    if (launch.generation == 0) {
        launch.generation = 1;
    }
    launch.pending = 1;
    launch.kind = g_launch_kind;
    snprintf(launch.path, sizeof(launch.path), "%s", g_launch_path);
    result = rs_store_write_launch(g_state_root, &launch);
    log_event("GAME/POPS captured path: write=%d path=%s", result,
              g_launch_path);
    return 0;
}

int module_start(SceSize args, void *argp) {
    SceUID thread;
    int key_config;
    int start_result;

    memset(g_launch_path, 0, sizeof(g_launch_path));
    g_launch_kind = 0;
    g_launch_valid = 0;
    g_logging_enabled = 0;
    key_config = kuKernelInitKeyConfig();
    if (key_config == PSP_INIT_KEYCONFIG_GAME ||
        key_config == PSP_INIT_KEYCONFIG_POPS) {
        if (capture_launch_path_once(g_launch_path, &g_launch_kind) == 0) {
            g_launch_valid = 1;
        }
    }
    g_psp_model = kuKernelGetModel();
    if (safe_mode_requested() || g_psp_model < 0 ||
        select_volume(args, argp) < 0)
        return 0;
    g_defer_game_io = g_psp_model == RS_PSP_GO_MODEL &&
                      key_config == PSP_INIT_KEYCONFIG_GAME;
    if (!g_defer_game_io && start_storage(key_config) < 0) return 0;
    if (key_config == PSP_INIT_KEYCONFIG_VSH) {
        thread = sceKernelCreateThread("RecentSortVsh", vsh_worker,
                                       RS_WORKER_PRIORITY,
                                       RS_VSH_STACK_SIZE, 0, NULL);
    } else if (key_config == PSP_INIT_KEYCONFIG_GAME ||
               key_config == PSP_INIT_KEYCONFIG_POPS) {
        thread = sceKernelCreateThread("RecentSortGame", game_worker,
                                       RS_WORKER_PRIORITY,
                                       RS_GAME_STACK_SIZE, 0, NULL);
    } else {
        log_event("ABORT: unsupported key config=%d", key_config);
        return 0;
    }

    if (thread >= 0) {
        start_result = sceKernelStartThread(thread, 0, NULL);
        if (start_result < 0) sceKernelDeleteThread(thread);
        if (!g_defer_game_io)
            log_event("Worker thread start=%d thread=%d", start_result,
                      (int)thread);
    } else {
        log_event("ABORT: worker thread creation failed: %d", (int)thread);
    }
    return 0;
}

int module_stop(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    return 0;
}
