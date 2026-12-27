/* what host/write_watch.c asks of Windows, for test.c: the record made by comparing with a copy */
#pragma once
#include <stdint.h>
typedef uintptr_t ULONG_PTR; typedef uint32_t DWORD; typedef int32_t LONG; typedef int CRITICAL_SECTION;
#define WRITE_WATCH_FLAG_RESET 1
#define InitializeCriticalSection(l) ((void)(l))
#define EnterCriticalSection(l) ((void)(l))
#define LeaveCriticalSection(l) ((void)(l))
#define InterlockedIncrement(p) (++*(p))
unsigned GetWriteWatch(DWORD flags, void *base, size_t size, void **pages, ULONG_PTR *n, DWORD *gran);
unsigned ResetWriteWatch(void *base, size_t size);
