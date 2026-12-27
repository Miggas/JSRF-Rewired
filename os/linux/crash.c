/* os/linux/crash.c -- what a crash leaves in the log on Linux: the signal, where, the registers, and the
   addresses in the program found on the stack (tools/symbols.sh names them from the program's own symbols). */
#define _GNU_SOURCE
#include <link.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>
#include "../../host/port_log.h"
#include "../../host/host.h"

extern char __executable_start[], etext[];

static int readable(unsigned long a) { unsigned char v; return mincore((void *)(a & ~4095ul), 4096, &v) == 0; }

static void on_crash(int sig, siginfo_t *info, void *context)
{
	static volatile sig_atomic_t again;
	const greg_t *r = ((ucontext_t *)context)->uc_mcontext.gregs;
	unsigned long at;
	int n = 0;
	if (again++)
		_exit(1);
	port_log("CRASH: signal %d (%s) at %08lx, address %p\n", sig, strsignal(sig), (unsigned long)r[REG_EIP], info->si_addr);
	port_log("  eax %08x ebx %08x ecx %08x edx %08x esi %08x edi %08x ebp %08x esp %08x\n", r[REG_EAX], r[REG_EBX], r[REG_ECX],
	         r[REG_EDX], r[REG_ESI], r[REG_EDI], r[REG_EBP], r[REG_ESP]);
	port_log("  on the stack:");
	for (at = (unsigned long)r[REG_ESP] & ~3ul; n < 48 && at < (unsigned long)r[REG_ESP] + 0x4000; at += 4) {
		if ((at & 4095) < 4 && !readable(at))
			break;
		if (*(unsigned long *)at >= (unsigned long)__executable_start && *(unsigned long *)at < (unsigned long)etext) {
			port_log(" %08lx", *(unsigned long *)at);
			n++;
		}
	}
	port_log("\n");
	signal(sig, SIG_DFL);
	raise(sig);
}
static void at_exit(void) { port_log("the process is exiting\n"); }

void host_crash_init(void)
{
	static const int kSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
	static char stack[65536];
	struct sigaction on;
	stack_t s;
	unsigned i;
	memset(&s, 0, sizeof s);          /* a stack of its own, for when the thread's has run out (the main thread's) */
	s.ss_sp = stack;
	s.ss_size = sizeof stack;
	sigaltstack(&s, NULL);
	memset(&on, 0, sizeof on);
	on.sa_sigaction = on_crash;
	on.sa_flags = SA_SIGINFO | SA_ONSTACK;
	for (i = 0; i < sizeof kSignals / sizeof kSignals[0]; i++)
		sigaction(kSignals[i], &on, NULL);
	signal(SIGPIPE, SIG_IGN);
	atexit(at_exit);
}
