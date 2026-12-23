#ifndef RECENT_SORT_MOCK_PSP_H
#define RECENT_SORT_MOCK_PSP_H

#include <stdint.h>

void mock_psp_reset(void);
unsigned int mock_psp_chstat_count(void);
unsigned int mock_psp_dread_count(void);
int mock_psp_get_tick(const char *path, int creation_time, uint64_t *tick);

#endif
