/* os/linux/thread_info.c -- what Linux tells of the program's threads and processors, for
   host/thread_load.cpp. */
#define _GNU_SOURCE
#include <dirent.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include "../os.h"

unsigned os_processor(void) { return (unsigned)sched_getcpu(); }
void os_exact_sleep(void) {}              /* they are (wait.c) */

static int line(const char *path, char *out, int size)
{
	FILE *f = fopen(path, "rb");
	size_t n;
	if (f == NULL)
		return 0;
	n = fread(out, 1, (size_t)size - 1, f);
	fclose(f);
	out[n] = 0;
	out[strcspn(out, "\r\n")] = 0;
	return n > 0;
}

void os_threads(OsThread each, void *context)
{
	const unsigned long long hz = (unsigned long long)sysconf(_SC_CLK_TCK);
	struct dirent *e;
	DIR *d = opendir("/proc/self/task");
	while (d != NULL && (e = readdir(d)) != NULL) {
		char path[300], text[512], *p;
		unsigned long long user, kernel;
		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof path, "/proc/self/task/%s/stat", e->d_name);
		/* after the name, which may hold anything, in brackets: the state and ten numbers, then the times */
		if (line(path, text, sizeof text) && (p = strrchr(text, ')')) != NULL
		    && sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &user, &kernel) == 2)
			each(context, (uint32_t)atoi(e->d_name), (user + kernel) * 10000000ull / hz);
	}
	if (d != NULL)
		closedir(d);
}

void os_thread_name(uint32_t id, char *out, int size)
{
	char path[64];
	snprintf(path, sizeof path, "/proc/self/task/%u/comm", id);
	if (!line(path, out, size))
		snprintf(out, (size_t)size, "?");
	/* threads the program started and nobody named have its own name */
	if (!strncmp(out, "jsrf_rewired", 12))
		snprintf(out, (size_t)size, "thread %u", id);
}

static volatile uint32_t s_seen;
static void on_look(int sig, siginfo_t *info, void *context)
{
	(void)sig; (void)info;
	s_seen = (uint32_t)((ucontext_t *)context)->uc_mcontext.gregs[REG_EIP];
}
int os_thread_looks(uint32_t id, uint32_t *at, int count)
{
	const struct timespec pause = { 0, 2000000 };
	struct sigaction on;
	int n, looks = 0;
	memset(&on, 0, sizeof on);
	on.sa_sigaction = on_look;
	on.sa_flags = SA_SIGINFO | SA_RESTART;
	sigaction(SIGUSR1, &on, NULL);
	for (n = 0; n < count; n++) {
		s_seen = 0;
		if (syscall(SYS_tgkill, getpid(), id, SIGUSR1) != 0)
			break;
		nanosleep(&pause, NULL);
		if (s_seen != 0)
			at[looks++] = s_seen;
	}
	return looks;
}

void os_place_name(uint32_t at, char *out, int size)
{
	extern char __executable_start[], etext[];
	if (at >= (uint32_t)(uintptr_t)__executable_start && at < (uint32_t)(uintptr_t)etext)
		snprintf(out, (size_t)size, "jsrf_rewired:%08x", at);
	else
		snprintf(out, (size_t)size, "a library:%08x", at);
}

int os_cpu_file(unsigned core, const char *file, char *out, int size)
{
	char path[128];
	snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%u/cpufreq/%s", core, file);
	return line(path, out, size);
}
