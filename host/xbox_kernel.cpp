/* port/host/xbox_kernel.cpp -- the Xbox kernel calls the game makes, for the native port.

   Memory: the Xbox's 64 MB of RAM is mapped at 0x80000000, where the kernel maps its contiguous memory
   (virtual 0x80000000 + physical), so "physical address = virtual & 0x03FFFFFF" holds: a resource's
   Data word (a physical address, as the game and Direct3D keep it) reads where it was allocated.
   Contiguous allocations come from it (first fit), never the first 64 KB, so no resource's Data is
   0. This needs a 32-bit program that may use the
   upper 2 GB (linked large-address-aware) on 64-bit Windows.

   The Direct3D library made the other kernel calls (events, the HAL, the AV pack); the port's
   Direct3D (src/D3D) makes none of them. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <stdlib.h>
#include "port_log.h"

#define ARENA_BASE  0x80000000u
#define ARENA_SIZE  0x04000000u            /* 64 MB, as the retail Xbox */
#define LOW_KEPT    0x10000u               /* physical 0 up is the kernel's on the Xbox: never handed out */

struct Block { DWORD start, size; };
static Block *g_blocks;                    /* sorted by start */
static int g_blockCount, g_blockCap;
static DWORD g_highWater;
static CRITICAL_SECTION g_memLock;
static int g_ready;

extern "C" void host_write_watch_on(void);   // host/write_watch.c

// Whether the arena can be written, and MEM_WRITE_WATCH's record of it works. Where the processor is
// emulated (Wine on Android) a write to watched memory can fault for good: Wine finds a page's first
// write by a fault, and the emulator can report that fault as a read. It did for an SSE store and not
// for a plain one, so both kinds are tried, one page in each 64 KB, with a fault caught.
static volatile LONG g_probing, g_probeFault;
extern "C" void host_probe_plain(void *at);
extern "C" void host_probe_sse(void *at);
extern "C" char host_probe_written[];
__asm__(".text\n.globl _host_probe_plain\n_host_probe_plain:\n\tmovl 4(%esp), %eax\n\tmovl $0, (%eax)\n"
        ".globl _host_probe_written\n_host_probe_written:\n\tret\n"
        ".globl _host_probe_sse\n_host_probe_sse:\n\tmovl 4(%esp), %eax\n\tpxor %xmm0, %xmm0\n\tmovdqu %xmm0, (%eax)\n\tret\n");

static LONG WINAPI OnProbe(EXCEPTION_POINTERS *e) {
	if (!g_probing || e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
	g_probeFault = 1;
	e->ContextRecord->Eip = (DWORD)(size_t)host_probe_written;   // past the write, to its return
	return EXCEPTION_CONTINUE_EXECUTION;
}

// NULL when all is well, else what isn't, with where
static const char *ProbeArena(int watched, DWORD *where) {
	static const struct { void (*write)(void *); const char *fault; } kinds[] = {
		{ host_probe_plain, "a plain write fails" }, { host_probe_sse, "an SSE write fails" },
	};
	const char *wrong = NULL;
	void *handler = AddVectoredExceptionHandler(1, OnProbe);
	g_probing = 1;
	for (int k = 0; k < 2 && !wrong; k++) {
		void *seen[2048];
		ULONG_PTR n = 2048;
		DWORD page, wrote = 0;
		if (watched) ResetWriteWatch((void *)ARENA_BASE, ARENA_SIZE);
		for (DWORD at = ARENA_BASE; at < ARENA_BASE + ARENA_SIZE && !wrong; at += 0x10000, wrote++) {
			g_probeFault = 0;
			kinds[k].write((void *)at);
			if (g_probeFault) {
				wrong = kinds[k].fault;
				*where = at;
			}
		}
		if (watched && !wrong && (GetWriteWatch(WRITE_WATCH_FLAG_RESET, (void *)ARENA_BASE, ARENA_SIZE, seen, &n, &page) != 0 || n != wrote)) {
			wrong = "the record misses writes";
			*where = ARENA_BASE;
		}
	}
	g_probing = 0;
	RemoveVectoredExceptionHandler(handler);
	return wrong;
}

extern "C" int host_kernel_init(void) {
	if (g_ready) return 1;
	// written pages tracked (host/write_watch.c): the renderer re-hashes a texture only when written
	// (RECOMP_WRITEWATCH=0: every texture hashed as before, to compare)
	const char *ww = getenv("RECOMP_WRITEWATCH");
	int watched = !(ww && ww[0] == '0');
	void *arena = watched ? VirtualAlloc((void *)ARENA_BASE, ARENA_SIZE, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE) : NULL;
	watched = arena == (void *)ARENA_BASE;
	const char *wrong;
	DWORD where = 0;
	if (watched && (wrong = ProbeArena(1, &where)) != NULL) {
		port_log("memory: written pages can't be tracked here (%s, at %08lx)\n", wrong, where);
		VirtualFree(arena, 0, MEM_RELEASE);
		watched = 0;
	}
	if (!watched) arena = VirtualAlloc((void *)ARENA_BASE, ARENA_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
	if (arena != (void *)ARENA_BASE) {
		port_log("memory: could not map the Xbox's RAM at 0x80000000 (%p): this needs 64-bit Windows\n", arena);
		return 0;
	}
	if (!watched && (wrong = ProbeArena(0, &where)) != NULL) port_log("memory: %s, at %08lx, without tracking too\n", wrong, where);
	InitializeCriticalSection(&g_memLock);
	g_blockCap = 4096;
	g_blocks = (Block *)malloc(g_blockCap * sizeof(Block));
	g_ready = 1;
	port_log("memory: Xbox RAM at 0x80000000 (64 MB)\n");
	if (watched) host_write_watch_on();
	return 1;
}

extern "C" DWORD xbox_ContiguousAllocatedBytes(void) { return g_highWater; }

static void *ContigAlloc(DWORD size, DWORD alignment) {
	if (!g_ready || !size) return NULL;
	if (alignment < 16) alignment = 16;
	size = (size + 15) & ~15u;
	EnterCriticalSection(&g_memLock);
	DWORD limit = ARENA_SIZE, at = LOW_KEPT;
	int slot = -1;
	for (int i = 0; i <= g_blockCount; i++) {
		DWORD gapEnd = i < g_blockCount ? g_blocks[i].start : limit;
		DWORD start = (at + alignment - 1) & ~(alignment - 1);
		if (start + size <= gapEnd) { slot = i; at = start; break; }
		if (i < g_blockCount) at = g_blocks[i].start + g_blocks[i].size;
	}
	void *p = NULL;
	if (slot >= 0) {
		if (g_blockCount == g_blockCap) {
			g_blockCap *= 2;
			g_blocks = (Block *)realloc(g_blocks, g_blockCap * sizeof(Block));
		}
		memmove(&g_blocks[slot + 1], &g_blocks[slot], (g_blockCount - slot) * sizeof(Block));
		g_blocks[slot].start = at;
		g_blocks[slot].size = size;
		g_blockCount++;
		if (at + size > g_highWater) g_highWater = at + size;
		p = (void *)(size_t)(ARENA_BASE + at);
		memset(p, 0, size);
	}
	LeaveCriticalSection(&g_memLock);
	if (!p) port_log("memory: contiguous memory exhausted (%lu bytes asked)\n", (unsigned long)size);
	return p;
}

static int FindBlock(DWORD off) {
	int lo = 0, hi = g_blockCount - 1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (g_blocks[mid].start == off) return mid;
		if (g_blocks[mid].start < off) lo = mid + 1; else hi = mid - 1;
	}
	return -1;
}

// The size of the block that starts at va, 0 if none does (host/write_watch.h)
extern "C" unsigned host_contiguous_size(unsigned va) {
	EnterCriticalSection(&g_memLock);
	int i = FindBlock(va - ARENA_BASE);
	unsigned size = i >= 0 ? g_blocks[i].size : 0;
	LeaveCriticalSection(&g_memLock);
	return size;
}

#define PORT_KERNEL(ret, name, decorated, params) \
	extern "C" ret WINAPI port_##name params __asm__("_" #name "@" #decorated); \
	extern "C" void *port_imp_##name __asm__("__imp__" #name "@" #decorated) = (void *)port_##name; \
	extern "C" ret WINAPI port_##name params

PORT_KERNEL(void *, MmAllocateContiguousMemoryEx, 20, (SIZE_T size, ULONG_PTR lowest, ULONG_PTR highest, ULONG_PTR alignment, ULONG protect)) {
	(void)lowest; (void)highest; (void)protect;
	return ContigAlloc((DWORD)size, alignment ? (DWORD)alignment : 4096);
}

PORT_KERNEL(void, MmFreeContiguousMemory, 4, (void *p)) {
	if (!p) return;
	EnterCriticalSection(&g_memLock);
	int i = FindBlock((DWORD)(size_t)p - ARENA_BASE);
	if (i >= 0) {
		memmove(&g_blocks[i], &g_blocks[i + 1], (g_blockCount - i - 1) * sizeof(Block));
		g_blockCount--;
	}
	LeaveCriticalSection(&g_memLock);
}
