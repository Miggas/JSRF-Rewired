/* port/host/port_log.cpp -- the port's log, jsrf_rewired.log in the working directory. The renderer (the
   recomp's C code) writes to stderr and stdout, so both are sent to the same file: one log with
   everything in order.

   Named logs ([debug] named_logs in jsrf_rewired.ini): the log's name says which
   renderer drew and when the game started, as the recomp's does (jsrf_rewired_vk_2026-12-25_12-18-00.log),
   so no run replaces another's. The log starts as jsrf_rewired.log, before the settings are read, and is
   moved to its name with what it holds. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <io.h>
#include <time.h>
#include "../../host/port_log.h"

static const char kPlain[] = "jsrf_rewired.log";
static int g_logOpen, g_logNamed;
static time_t g_logStart;

static void port_log_to(const char *name, const char *mode) {
	if (freopen(name, mode, stderr)) {
		// without a console (the exe is a Windows program) stdout has no descriptor to point at
		// the log: it is given one first
		if (_fileno(stdout) < 0) freopen("NUL", "w", stdout);
		_dup2(_fileno(stderr), _fileno(stdout));
		setvbuf(stdout, NULL, _IONBF, 0);
	}
	setvbuf(stderr, NULL, _IONBF, 0);
}

static void port_log_open(void) {
	g_logOpen = 1;
	g_logStart = time(NULL);
	port_log_to(kPlain, "w");
}

extern "C" void port_log_named(void) {
	char stamp[32], name[64];
	wchar_t wide[64];
	const char *r = getenv("RECOMP_RENDERER");
	if (!g_logOpen || g_logNamed) return;
	strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", localtime(&g_logStart));
	snprintf(name, sizeof name, "jsrf_rewired_%s_%s.log",
	         r && r[0] == 'v' ? "vk" : r && r[0] == 's' ? "sw" : "gl", stamp);
	mbstowcs(wide, name, 64);
	// (the game's A file functions take Xbox paths)
	if (!CopyFileW(L"jsrf_rewired.log", wide, FALSE)) {
		port_log("named logs: %s can't be made (error %lu)\n", name, GetLastError());
		return;
	}
	g_logNamed = 1;
	port_log_to(name, "a");
	DeleteFileW(L"jsrf_rewired.log");
}

extern "C" void port_log(const char *fmt, ...) {
	va_list ap;
	if (!g_logOpen) port_log_open();
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}
