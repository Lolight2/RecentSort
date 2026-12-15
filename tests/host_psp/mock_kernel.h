/* Minimal synchronous worker harness. The real plugin owns all I/O decisions. */
#include "pspiofilemgr.h"
#include <assert.h>
#include <stdlib.h>
typedef unsigned int SceSize;
typedef struct { unsigned int Buttons; } SceCtrlData;
#define PSP_MODULE_INFO(...)
#define PSP_O_APPEND 0x100
#define PSP_O_RDWR 3
#define PSP_CTRL_RTRIGGER 0x200
#define PSP_INIT_KEYCONFIG_VSH 256
#define PSP_INIT_KEYCONFIG_GAME 512
#define PSP_INIT_KEYCONFIG_POPS 768
#define PSP_MEMORY_PARTITION_USER 2
#define PSP_SMEM_Low 0
static void (*mock_delay_hook)(unsigned int);
#define sceKernelDelayThread(us) do { if (mock_delay_hook) mock_delay_hook(us); } while (0)
#define sceRtcGetTickResolution() 1000000U
#define sceRtcGetCurrentClockLocalTime(t) ((void)(t), -1)
static unsigned int pspSdkSetK1(unsigned int x) { return x; }
static int sctrlKernelSetUserLevel(int x) { return x; }
#define sceKernelDeleteThread(x) ((void)(x))
static int mock_model;
#define kuKernelGetModel() mock_model
#define kuKernelInitKeyConfig() mode
#define sceKernelInitFileName() mock_init_file
#define sctrlSEGetUmdFile() mock_umd_file
#define sceCtrlPeekBufferPositive(p,n) ((p)->Buttons=held, (n))
static int mode;
static unsigned int held;
static const char *mock_init_file, *mock_umd_file;
static void *blocks[2];
static int mock_defer_thread;
static int (*worker)(SceSize, void *);
static int sceKernelAllocPartitionMemory(int p, const char *name, int type,
                                          size_t size, void *addr) {
    int i = blocks[0] != NULL;
    assert(mode == PSP_INIT_KEYCONFIG_VSH && !blocks[i] && p == 2 && name &&
           !type && !addr && size == sizeof(RsInventory));
    blocks[i] = malloc(size);
    return blocks[i] ? i : -1;
}
static void *sceKernelGetBlockHeadAddr(int id) { return blocks[id]; }
static void sceKernelFreePartitionMemory(int id) { free(blocks[id]); blocks[id] = NULL; }
static int sceKernelCreateThread(const char *name, int (*fn)(SceSize, void *),
                                 int priority, int size, int attr, void *opt) {
    assert(name && fn && priority && size && !attr && !opt);
    worker = fn;
    return 1;
}
static int sceKernelStartThread(int id, SceSize args, void *argp) {
    assert(id == 1);
    return mock_defer_thread ? 0 : worker(args, argp);
}
