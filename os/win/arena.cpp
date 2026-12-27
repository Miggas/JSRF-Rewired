/* os/win/arena.cpp -- the Xbox's RAM at 0x80000000 on Windows, with a record of the pages written:
   MEM_WRITE_WATCH. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../os.h"
#include "../../host/port_log.h"

#define ARENA_BASE  0x80000000u
#define ARENA_SIZE  0x04000000u            /* 64 MB, as the retail Xbox */
#define PAGE        4096u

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

extern "C" int os_arena_map(int watched) {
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
	if (watched) ResetWriteWatch((void *)ARENA_BASE, ARENA_SIZE);
	return watched ? 2 : 1;
}

extern "C" int os_arena_written(uint32_t *pages, int most) {
	// (an address is as wide as a page's number here: the list is turned into numbers in place)
	ULONG_PTR n = (ULONG_PTR)most;
	DWORD page;
	if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, (void *)ARENA_BASE, ARENA_SIZE, (void **)pages, &n, &page) != 0) return -1;
	for (ULONG_PTR i = 0; i < n; i++) pages[i] = (pages[i] - ARENA_BASE) / PAGE;
	return (int)n;
}
