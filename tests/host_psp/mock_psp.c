#define _GNU_SOURCE

#include "mock_psp.h"
#include "pspiofilemgr.h"
#include "psprtc.h"

#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <strings.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#define MOCK_HANDLES 24
#define MOCK_METADATA 1024
#define MOCK_PATH_MAX 512

enum MockHandleKind {
    MOCK_HANDLE_NONE,
    MOCK_HANDLE_FILE,
    MOCK_HANDLE_DIR
};

typedef struct MockHandle {
    enum MockHandleKind kind;
    FILE *file;
    DIR *directory;
    char path[MOCK_PATH_MAX];
} MockHandle;

typedef struct MockMetadata {
    int used;
    dev_t device;
    ino_t inode;
    char path[MOCK_PATH_MAX];
    ScePspDateTime ctime;
    ScePspDateTime mtime;
} MockMetadata;

static MockHandle g_handles[MOCK_HANDLES];
static MockMetadata g_metadata[MOCK_METADATA];
static unsigned int g_chstat_count;
static unsigned int g_dread_count;
const char *mock_write_root;
int mock_block_io;

static void check_write_root(const char *path) {
    if (mock_write_root) {
        size_t n = strlen(mock_write_root);
        assert(!strncmp(path, mock_write_root, n) && (!path[n] || path[n] == '/'));
        assert(!strstr(path, "RecentSort.ini"));
    }
}
const char *mock_fail_write;
const char *mock_fail_path;

static int resolve_case_path(const char *path, char out[MOCK_PATH_MAX]) {
    char copy[MOCK_PATH_MAX];
    char *context = NULL;
    char *component;
    out[0] = 0;
    if (snprintf(copy, sizeof(copy), "%s", path) >= (int)sizeof(copy)) {
        return -1;
    }
    component = strtok_r(copy, "/", &context);
    while (component != NULL) {
        const char *parent = out[0] != 0 ? out : ".";
        DIR *directory = opendir(parent);
        struct dirent *entry;
        int found = 0;
        if (directory == NULL) {
            return -1;
        }
        while ((entry = readdir(directory)) != NULL) {
            if (strcasecmp(entry->d_name, component) == 0) {
                size_t used = strlen(out);
                int written = snprintf(out + used, MOCK_PATH_MAX - used,
                                       "%s%s", used != 0 ? "/" : "",
                                       entry->d_name);
                if (written < 0 || (size_t)written >= MOCK_PATH_MAX - used) {
                    closedir(directory);
                    return -1;
                }
                found = 1;
                break;
            }
        }
        closedir(directory);
        if (!found) {
            return -1;
        }
        component = strtok_r(NULL, "/", &context);
    }
    return 0;
}

static int host_stat_path(const char *path, struct stat *host_stat) {
    char resolved[MOCK_PATH_MAX];
    if (stat(path, host_stat) == 0) {
        return 0;
    }
    return resolve_case_path(path, resolved) == 0 ?
        stat(resolved, host_stat) : -1;
}

static MockHandle *allocate_handle(void) {
    unsigned int index;
    for (index = 0; index < MOCK_HANDLES; ++index) {
        if (g_handles[index].kind == MOCK_HANDLE_NONE) {
            return &g_handles[index];
        }
    }
    return NULL;
}

static SceUID handle_id(const MockHandle *handle) {
    return (SceUID)(handle - g_handles + 1);
}

static MockHandle *get_handle(SceUID id) {
    int index = id - 1;
    return index >= 0 && index < MOCK_HANDLES ? &g_handles[index] : NULL;
}

static uint64_t path_tick(const char *path) {
    uint64_t value = UINT64_C(1469598103934665603);
    const unsigned char *cursor = (const unsigned char *)path;
    while (*cursor != 0) {
        value ^= *cursor++;
        value *= UINT64_C(1099511628211);
    }
    return UINT64_C(1000000000) + value % UINT64_C(500000000);
}

static MockMetadata *metadata_for(const char *path) {
    struct stat host_stat;
    int have_stat = host_stat_path(path, &host_stat) == 0;
    unsigned int index;
    for (index = 0; index < MOCK_METADATA; ++index) {
        if (g_metadata[index].used &&
            ((have_stat && g_metadata[index].device == host_stat.st_dev &&
              g_metadata[index].inode == host_stat.st_ino) ||
             strcmp(g_metadata[index].path, path) == 0)) {
            return &g_metadata[index];
        }
    }
    for (index = 0; index < MOCK_METADATA; ++index) {
        if (!g_metadata[index].used) {
            uint64_t tick = path_tick(path);
            MockMetadata *metadata = &g_metadata[index];
            memset(metadata, 0, sizeof(*metadata));
            metadata->used = 1;
            if (have_stat) {
                metadata->device = host_stat.st_dev;
                metadata->inode = host_stat.st_ino;
            }
            snprintf(metadata->path, sizeof(metadata->path), "%s", path);
            sceRtcSetTick(&metadata->ctime, &tick);
            tick += 1;
            sceRtcSetTick(&metadata->mtime, &tick);
            return metadata;
        }
    }
    return NULL;
}

void mock_psp_reset(void) {
    memset(g_handles, 0, sizeof(g_handles));
    memset(g_metadata, 0, sizeof(g_metadata));
    g_chstat_count = 0;
    g_dread_count = 0;
}

unsigned int mock_psp_dread_count(void) {
    return g_dread_count;
}

unsigned int mock_psp_chstat_count(void) {
    return g_chstat_count;
}

int mock_psp_get_tick(const char *path, int creation_time, uint64_t *tick) {
    MockMetadata *metadata = metadata_for(path);
    if (metadata == NULL) {
        return -1;
    }
    return sceRtcGetTick(creation_time ? &metadata->ctime : &metadata->mtime,
                         tick);
}

SceUID sceIoOpen(const char *path, int flags, int mode) {
    assert(!mock_block_io);
    MockHandle *handle = allocate_handle();
    /* The Go hibernation probe opens RDWR but must never truncate. */
    const char *open_mode = (flags & 3) == 3 ? "r+b" :
        (flags & PSP_O_WRONLY) != 0 ? "wb" : "rb";
    (void)mode;
    if (handle == NULL) {
        return -1;
    }
    if ((flags & 3) == PSP_O_WRONLY) check_write_root(path);
    if ((flags & PSP_O_WRONLY) && mock_fail_write && strstr(path, mock_fail_write))
        return -1;
    handle->file = fopen(path, (flags & PSP_O_EXCL) ? "wbx" :
        (flags & 0x100) ? "ab" : open_mode);
    if (handle->file == NULL) {
        return -1;
    }
    handle->kind = MOCK_HANDLE_FILE;
    return handle_id(handle);
}

int sceIoRead(SceUID fd, void *buffer, unsigned int size) {
    MockHandle *handle = get_handle(fd);
    return handle != NULL && handle->kind == MOCK_HANDLE_FILE ?
        (int)fread(buffer, 1, size, handle->file) : -1;
}

int sceIoWrite(SceUID fd, const void *buffer, unsigned int size) {
    MockHandle *handle = get_handle(fd);
    return handle != NULL && handle->kind == MOCK_HANDLE_FILE ?
        (int)fwrite(buffer, 1, size, handle->file) : -1;
}

int sceIoClose(SceUID fd) {
    MockHandle *handle = get_handle(fd);
    int result;
    if (handle == NULL || handle->kind != MOCK_HANDLE_FILE) {
        return -1;
    }
    result = fclose(handle->file);
    memset(handle, 0, sizeof(*handle));
    return result;
}

int sceIoGetstat(const char *path, SceIoStat *stat_out) {
    assert(!mock_block_io);
    struct stat host_stat;
    MockMetadata *metadata;
    if (host_stat_path(path, &host_stat) != 0) {
        return (int)0x80010002U;
    }
    metadata = metadata_for(path);
    if (metadata == NULL) {
        return -2;
    }
    memset(stat_out, 0, sizeof(*stat_out));
    stat_out->st_mode = S_ISDIR(host_stat.st_mode) ? FIO_S_IFDIR : 0;
    stat_out->st_size = host_stat.st_size;
    stat_out->sce_st_ctime = metadata->ctime;
    stat_out->sce_st_mtime = metadata->mtime;
    stat_out->st_private[0] = (unsigned int)host_stat.st_ino;
    stat_out->st_private[1] =
        (unsigned int)((uint64_t)host_stat.st_ino >> 32);
    stat_out->st_private[2] = (unsigned int)host_stat.st_dev;
    return 0;
}

int sceIoMkdir(const char *path, int mode) {
    assert(!mock_block_io);
    check_write_root(path);
    return mkdir(path, (mode_t)mode);
}

SceUID sceIoDopen(const char *path) {
    assert(!mock_block_io);
    MockHandle *handle = allocate_handle();
    if (handle == NULL) {
        return -1;
    }
    handle->directory = opendir(path);
    if (handle->directory == NULL) {
        return -1;
    }
    handle->kind = MOCK_HANDLE_DIR;
    snprintf(handle->path, sizeof(handle->path), "%s", path);
    return handle_id(handle);
}

int sceIoDread(SceUID fd, SceIoDirent *entry) {
    ++g_dread_count;
    MockHandle *handle = get_handle(fd);
    struct dirent *host_entry;
    char child[MOCK_PATH_MAX];
    if (handle == NULL || handle->kind != MOCK_HANDLE_DIR) {
        return -1;
    }
    host_entry = readdir(handle->directory);
    if (host_entry == NULL) {
        return 0;
    }
    memset(entry, 0, sizeof(*entry));
    snprintf(entry->d_name, sizeof(entry->d_name), "%s", host_entry->d_name);
    if (snprintf(child, sizeof(child), "%s/%s", handle->path,
                 host_entry->d_name) >= (int)sizeof(child) ||
        sceIoGetstat(child, &entry->d_stat) < 0) {
        return -1;
    }
    return 1;
}

int sceIoDclose(SceUID fd) {
    MockHandle *handle = get_handle(fd);
    int result;
    if (handle == NULL || handle->kind != MOCK_HANDLE_DIR) {
        return -1;
    }
    result = closedir(handle->directory);
    memset(handle, 0, sizeof(*handle));
    return result;
}

int sceIoChstat(const char *path, SceIoStat *stat_in, int bits) {
    struct stat host_stat;
    MockMetadata *metadata;
    if (host_stat_path(path, &host_stat) != 0) {
        return (int)0x80010002U;
    }
    metadata = metadata_for(path);
    if (metadata == NULL) {
        return -2;
    }
    if (mock_fail_path && !strcasecmp(path, mock_fail_path)) return -4;
    if ((bits & 0x08) != 0) {
        metadata->ctime = stat_in->sce_st_ctime;
    }
    if ((bits & 0x20) != 0) {
        metadata->mtime = stat_in->sce_st_mtime;
    }
    if ((bits & (0x08 | 0x20)) == 0) {
        return -3;
    }
    ++g_chstat_count;
    return 0;
}

int sceRtcGetTick(const ScePspDateTime *date, uint64_t *tick) {
    *tick = (uint64_t)date->year |
            ((uint64_t)date->month << 16) |
            ((uint64_t)date->day << 32) |
            ((uint64_t)date->hour << 48);
    return 0;
}

int sceRtcSetTick(ScePspDateTime *date, const uint64_t *tick) {
    memset(date, 0, sizeof(*date));
    date->year = (uint16_t)*tick;
    date->month = (uint16_t)(*tick >> 16);
    date->day = (uint16_t)(*tick >> 32);
    date->hour = (uint16_t)(*tick >> 48);
    return 0;
}

int sceRtcGetCurrentTick(uint64_t *tick) {
    *tick = UINT64_C(1000000000000);
    return 0;
}
