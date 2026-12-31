// AROS's basics, as far as rom/filesys/fat/cache.c needs them (make test-fatcache)
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t ULONG; typedef int32_t LONG; typedef uint16_t UWORD; typedef uint8_t UBYTE; typedef int8_t BYTE;
typedef uint64_t UQUAD; typedef uintptr_t IPTR; typedef void* APTR; typedef int BOOL;
#define VOID void
#define TRUE 1
#define FALSE 0
struct ExecBase; struct DosLibrary;
