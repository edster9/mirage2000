#pragma once
#include <exec/lists.h>
#define MEMF_PUBLIC 1
#define MEMF_CLEAR 2
static inline APTR AllocVec(size_t n, ULONG flags) { void* p = malloc(n); if (p) memset(p, flags & MEMF_CLEAR ? 0 : 0xA5, n); return p; }
#define FreeVec free
#define CopyMem(from, to, n) memcpy(to, from, n)
