#pragma once
#include <stdint.h>
typedef uint32_t SaSi_PalMutex;
inline uint32_t SaSi_PalMutexUnlock(SaSi_PalMutex* m) { *m = 0; return 0; }
