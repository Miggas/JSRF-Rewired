/* os/linux/port_log.c -- the port's log on Linux: jsrf_rewired.log beside the program, with what the renderer and
   the libraries write to stderr and stdout, so everything is in one file in order. Started from a terminal,
   it shows there instead when JSRF_PORT_TERMINAL is set. Named logs: as os/win/port_log.cpp. */
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "../os.h"
#include "../../host/port_log.h"

static pthread_once_t s_once = PTHREAD_ONCE_INIT;
static char s_path[PATH_MAX];
static time_t s_start;
static int s_named;

static void start(void)
{
	s_start = time(NULL);
	if (getenv("JSRF_PORT_TERMINAL") == NULL) {
		snprintf(s_path, sizeof s_path, "%.4000sjsrf_rewired.log", os_program_dir());
		if (freopen(s_path, "w", stderr) != NULL)
			dup2(fileno(stderr), fileno(stdout));
		else
			s_path[0] = 0;
	}
	setvbuf(stderr, NULL, _IONBF, 0);
	setvbuf(stdout, NULL, _IONBF, 0);
}

/* the open file goes on under its new name */
void port_log_named(void)
{
	char stamp[32], path[PATH_MAX];
	const char *r = getenv("RECOMP_RENDERER");
	if (s_named || !s_path[0])
		return;
	strftime(stamp, sizeof stamp, "%Y-%m-%d_%H-%M-%S", localtime(&s_start));
	snprintf(path, sizeof path, "%.4000sjsrf_rewired_%s_%s.log", os_program_dir(), r && r[0] == 'v' ? "vk" : "gl", stamp);
	if (rename(s_path, path) == 0)
		s_named = 1;
	else
		port_log("named logs: %s can't be made\n", path);
}

void port_log(const char *fmt, ...)
{
	va_list ap;
	pthread_once(&s_once, start);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}
