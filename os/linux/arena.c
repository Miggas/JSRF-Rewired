/* os/linux/arena.c -- the Xbox's RAM at 0x80000000 on Linux, with a record of the pages written where the
   kernel keeps one: userfaultfd's asynchronous write protection, read and set again in one call by
   PAGEMAP_SCAN (Linux 6.7 on; SteamOS 3.7). A write to a protected page costs a fault the kernel settles by
   itself, and it sees every write: the game's, a file read's, the renderer's. Older kernels: no record,
   and the renderer hashes textures as with RECOMP_WRITEWATCH=0.

   A 32-bit program may use the addresses from 0x80000000 up on a 64-bit kernel, the only kind the game's
   computers have. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/types.h>
#include "../os.h"
#include "../../host/port_log.h"

#define ARENA_BASE 0x80000000u
#define ARENA_SIZE 0x04000000u
#define PAGE       4096u
#define PAGES      (ARENA_SIZE / PAGE)
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

/* linux/userfaultfd.h's and linux/fs.h's, as of 6.7: the headers at hand may be older */
#define UFFD_API_VERSION  0xAAull
#define UFFD_USER_MODE    1
#define FEATURE_WP_UNPOPULATED (1ull << 13)
#define FEATURE_WP_ASYNC  (1ull << 15)
#define REGISTER_WP       (1ull << 1)
struct uffd_api { __u64 api, features, ioctls; };
struct uffd_register { __u64 start, len, mode, ioctls; };
#define IOC_API      _IOWR(0xAA, 0x3F, struct uffd_api)
#define IOC_REGISTER _IOWR(0xAA, 0x00, struct uffd_register)
#define PAGE_WRITTEN (1ull << 1)
#define SCAN_PROTECT     1                /* protect again the pages told */
#define SCAN_CHECK_ASYNC 2
struct region { __u64 start, end, categories; };
struct scan { __u64 size, flags, start, end, walk_end, vec, vec_len, max_pages, inverted, mask, any, ret; };
#define IOC_SCAN _IOWR('f', 16, struct scan)

static int s_uffd = -1, s_pagemap = -1;

/* one call: the written pages from `from` on, and them protected again; *next is where it got to */
static int scan(uint32_t from, struct region *r, int most, uint32_t *next)
{
	struct scan s;
	int n;
	memset(&s, 0, sizeof s);
	s.size = sizeof s;
	s.flags = SCAN_PROTECT | SCAN_CHECK_ASYNC;
	s.start = from;
	s.end = (__u64)ARENA_BASE + ARENA_SIZE;
	s.vec = (__u64)(uintptr_t)r;
	s.vec_len = (__u64)most;
	s.mask = s.ret = PAGE_WRITTEN;
	do n = ioctl(s_pagemap, IOC_SCAN, &s); while (n < 0 && errno == EINTR);
	*next = (uint32_t)s.walk_end;
	return n;
}

static int written(uint32_t *pages, int most)
{
	struct region r[256];
	uint32_t at = ARENA_BASE, next, p;
	int count = 0, n, i;
	while (at < ARENA_BASE + ARENA_SIZE) {
		n = scan(at, r, 256, &next);
		if (n < 0)
			return -1;
		for (i = 0; i < n; i++)
			for (p = (uint32_t)r[i].start; p < (uint32_t)r[i].end && count < most; p += PAGE)
				pages[count++] = (p - ARENA_BASE) / PAGE;
		if (n < 256 || next <= at)
			break;
		at = next;
	}
	return count;
}
/* (the caller asks with room for every page, so none is lost) */
int os_arena_written(uint32_t *pages, int most) { return s_pagemap < 0 ? -1 : written(pages, most); }

static const char *record_on(void)
{
	static uint32_t pages[PAGES];
	struct uffd_api api = { UFFD_API_VERSION, FEATURE_WP_ASYNC | FEATURE_WP_UNPOPULATED, 0 };
	struct uffd_register reg = { ARENA_BASE, ARENA_SIZE, REGISTER_WP, 0 };
	volatile uint8_t *ram = (volatile uint8_t *)(uintptr_t)ARENA_BASE;
	int n;
	s_uffd = (int)syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE);
	if (s_uffd < 0)
		return "userfaultfd isn't allowed";
	if (ioctl(s_uffd, IOC_API, &api) != 0)
		return "the kernel is older than 6.7";
	if (ioctl(s_uffd, IOC_REGISTER, &reg) != 0)
		return "the memory can't be watched";
	s_pagemap = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
	if (s_pagemap < 0)
		return "/proc/self/pagemap can't be read";
	if (written(pages, PAGES) < 0)
		return "the kernel doesn't tell written pages";
	/* and it is right: two pages written, those two told, then none */
	ram[5 * PAGE] = 0;
	ram[ARENA_SIZE - 1] = 0;
	n = written(pages, PAGES);
	if (n != 2 || pages[0] != 5 || pages[1] != PAGES - 1 || written(pages, PAGES) != 0)
		return "the record is wrong";
	return NULL;
}

int os_arena_map(int watch)
{
	const char *wrong;
	void *at = mmap((void *)(uintptr_t)ARENA_BASE, ARENA_SIZE, PROT_READ | PROT_WRITE,
	                MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	if (at != (void *)(uintptr_t)ARENA_BASE) {
		port_log("memory: could not map the Xbox's RAM at 0x80000000 (%s): this needs a 64-bit Linux\n",
		         at == MAP_FAILED ? strerror(errno) : "it went elsewhere");
		return 0;
	}
	if (!watch)
		return 1;
	wrong = record_on();
	if (wrong == NULL)
		return 2;
	port_log("memory: written pages can't be tracked here (%s)\n", wrong);
	if (s_pagemap >= 0) close(s_pagemap);
	if (s_uffd >= 0) close(s_uffd);       /* (the protection goes with it) */
	s_pagemap = s_uffd = -1;
	return 1;
}
