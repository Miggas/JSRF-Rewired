/* os/linux/heap.c -- Win32's memory functions on Linux */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <windows.h>

/* ---- VirtualAlloc: each block mapped by itself, with what is known of it in the page before. The blocks are
   in a list, and only one that is there is freed: the game frees some twice (FileManager::WriteCombinedImage0,
   the graffiti sheet's last tag), which on Windows is an error it doesn't look at ---- */
#define PAGE 4096u
typedef struct Block { struct Block *next; size_t all; } Block;
static Block *s_blocks;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

LPVOID WINAPI VirtualAlloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect)
{
	const size_t all = ((size + PAGE - 1) & ~(size_t)(PAGE - 1)) + PAGE;
	Block *b;
	(void)protect;
	if (address != NULL)              /* (committing what was reserved, which here is there already) */
		return type & MEM_COMMIT ? address : NULL;
	if (size == 0) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return NULL;
	}
	b = mmap(NULL, all, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (b == MAP_FAILED) {
		SetLastError(ERROR_NOT_ENOUGH_MEMORY);
		return NULL;
	}
	b->all = all;
	pthread_mutex_lock(&s_lock);
	b->next = s_blocks;
	s_blocks = b;
	pthread_mutex_unlock(&s_lock);
	return (char *)b + PAGE;
}
BOOL WINAPI VirtualFree(LPVOID address, SIZE_T size, DWORD type)
{
	Block **at, *b;
	(void)size;
	if (!(type & MEM_RELEASE))
		return address != NULL;       /* (decommitting: it stays) */
	pthread_mutex_lock(&s_lock);
	for (at = &s_blocks; (b = *at) != NULL && (char *)b + PAGE != (char *)address; at = &b->next)
		;
	if (b != NULL)
		*at = b->next;
	pthread_mutex_unlock(&s_lock);
	if (b == NULL) {
		SetLastError(ERROR_INVALID_ADDRESS);
		return FALSE;
	}
	return munmap(b, b->all) == 0;
}
BOOL WINAPI VirtualProtect(LPVOID address, SIZE_T size, DWORD protect, PDWORD old)
{
	(void)address; (void)size; (void)protect;     /* the game only asks for uncached memory */
	if (old != NULL)
		*old = PAGE_READWRITE;
	return TRUE;
}
HGLOBAL WINAPI GlobalAlloc(UINT flags, SIZE_T bytes) { return flags & GMEM_ZEROINIT ? calloc(1, bytes ? bytes : 1) : malloc(bytes ? bytes : 1); }
HGLOBAL WINAPI GlobalFree(HGLOBAL mem) { free(mem); return NULL; }
HLOCAL WINAPI LocalFree(HLOCAL mem) { free(mem); return NULL; }
HANDLE WINAPI GetProcessHeap(void) { return (HANDLE)1; }
LPVOID WINAPI HeapAlloc(HANDLE heap, DWORD flags, SIZE_T bytes) { (void)heap; return flags & HEAP_ZERO_MEMORY ? calloc(1, bytes ? bytes : 1) : malloc(bytes ? bytes : 1); }
BOOL WINAPI HeapFree(HANDLE heap, DWORD flags, LPVOID mem) { (void)heap; (void)flags; free(mem); return TRUE; }
BOOL WINAPI HeapDestroy(HANDLE heap) { (void)heap; return TRUE; }
