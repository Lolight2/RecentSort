#ifndef HOST_PSPIOFILEMGR_H
#define HOST_PSPIOFILEMGR_H

#include "psprtc.h"

#include <stdint.h>

typedef int SceUID;

typedef struct SceIoStat {
    uint32_t st_mode;
    uint32_t st_attr;
    int64_t st_size;
    ScePspDateTime sce_st_ctime;
    ScePspDateTime sce_st_atime;
    ScePspDateTime sce_st_mtime;
    uint32_t st_private[6];
} SceIoStat;

typedef struct SceIoDirent {
    SceIoStat d_stat;
    char d_name[256];
} SceIoDirent;

#define FIO_S_IFDIR UINT32_C(0x1000)
#define FIO_S_ISDIR(mode) (((mode) & FIO_S_IFDIR) != 0)

#define PSP_O_RDONLY UINT32_C(0x0001)
#define PSP_O_WRONLY UINT32_C(0x0002)
#define PSP_O_CREAT  UINT32_C(0x0200)
#define PSP_O_EXCL   UINT32_C(0x0800)
#define PSP_O_TRUNC  UINT32_C(0x0400)

SceUID sceIoOpen(const char *path, int flags, int mode);
int sceIoRead(SceUID fd, void *buffer, unsigned int size);
int sceIoWrite(SceUID fd, const void *buffer, unsigned int size);
int sceIoClose(SceUID fd);
int sceIoGetstat(const char *path, SceIoStat *stat_out);
int sceIoMkdir(const char *path, int mode);
SceUID sceIoDopen(const char *path);
int sceIoDread(SceUID fd, SceIoDirent *entry);
int sceIoDclose(SceUID fd);
int sceIoChstat(const char *path, SceIoStat *stat_in, int bits);

#endif
