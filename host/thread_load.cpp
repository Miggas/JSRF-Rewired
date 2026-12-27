/* host/thread_load.cpp -- how much of a processor core each thread uses, in the log: once a minute,
   the threads over 2%; and whenever one takes over 85% of a core for ten seconds, that at once, with
   where it was in 200 looks at it (addresses in steps of 64 bytes: a waiting loop is one or two of
   them, work is many). A thread goes by its name, or by where it starts.

   And every ten seconds what the main thread's frames cost (frame_load.h) and, on Linux and under Wine,
   the clock of the processor it runs on, read from the system's own files twice a second: a processor
   that isn't kept busy may be clocked down, and the same work then takes longer. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "port_log.h"
#include "wait.h"
#include "../os/os.h"
#include "frame_load.h"
#include "../render/spent.h"

extern "C" HostWait g_frame_wait;   // d3d_present.c

extern "C" {
long host_swap_count(void);
}

namespace {

const int   kThreads = 64;
const DWORD kWindow = 10000;       // ms
const int   kWindows = 6;          // of them a minute's line
const int   kLooks = 200;

struct Load {
	DWORD     id;
	bool      seen;
	char      name[48];
	ULONGLONG last;                // its processor time so far, in 100 ns
	double    window, minute;      // spent in this window and this minute, in ms
};
Load  s_load[kThreads];
int   s_loads;
DWORD s_mainId;

// Adds what each thread spent since the last call
void Add(void *, uint32_t id, unsigned long long spent) {
	int i = 0;
	while (i < s_loads && s_load[i].id != id) i++;
	if (i == s_loads && s_loads < kThreads) {
		memset(&s_load[i], 0, sizeof s_load[i]);
		s_load[i].id = id;
		if (id == s_mainId) strcpy(s_load[i].name, "main");
		else os_thread_name(id, s_load[i].name, sizeof s_load[i].name);
		s_loads++;
	}
	if (i < s_loads) {
		s_load[i].seen = true;
		s_load[i].window = spent > s_load[i].last ? (double)(spent - s_load[i].last) / 10000.0 : 0.0;
		s_load[i].minute += s_load[i].window;
		s_load[i].last = spent;
	}
}
void Measure() {
	for (int i = 0; i < s_loads; i++) s_load[i].seen = false;
	os_threads(Add, NULL);
	int kept = 0;                  // the ended ones go
	for (int i = 0; i < s_loads; i++) {
		if (s_load[i].seen) s_load[kept++] = s_load[i];
	}
	s_loads = kept;
}

// Where a busy thread is
void Look(const Load & load) {
	static uint32_t at[kLooks];
	static struct { DWORD at; int count; } place[kLooks];
	int places = 0, looks = os_thread_looks(load.id, at, kLooks);
	for (int n = 0; n < looks; n++) {
		int i = 0;
		while (i < places && place[i].at != (at[n] & ~63u)) i++;
		if (i == places) {
			place[places].at = at[n] & ~63u;
			place[places++].count = 0;
		}
		place[i].count++;
	}
	port_log("  %s, in %d looks at %d places:", load.name, looks, places);
	for (int shown = 0; shown < 10; shown++) {
		int best = -1;
		for (int i = 0; i < places; i++) {
			if (place[i].count > 0 && (best < 0 || place[i].count > place[best].count)) best = i;
		}
		if (best < 0) break;
		char where[80];
		os_place_name(place[best].at, where, sizeof where);
		port_log(" %s %d", where, place[best].count);
		place[best].count = 0;
	}
	port_log("\n");
}

// The clock, for as long as a window lasts
struct Clock { double sum, least, most; int n; };
void WatchClock(Clock * c) {
	char text[32];
	memset(c, 0, sizeof *c);
	for (DWORD t = 0; t < kWindow; t += 500) {
		Sleep(500);
		double ghz = os_cpu_file(g_frame_load.core, "scaling_cur_freq", text, sizeof text) ? atof(text) / 1e6 : 0.0;
		g_frame_load.clock = ghz;
		if (ghz <= 0.0) continue;
		if (!c->n || ghz < c->least) c->least = ghz;
		if (ghz > c->most) c->most = ghz;
		c->sum += ghz;
		c->n++;
	}
}

void ReportFrames(const Clock & c) {
	static unsigned s_frames, s_late;
	static double s_work;
	static unsigned s_leftOut;
	unsigned leftOut = g_frame_load.left_out - s_leftOut;
	s_leftOut += leftOut;
	unsigned frames = g_frame_load.frames - s_frames, late = g_frame_load.late - s_late;
	double work = g_frame_load.work - s_work;
	static RenderSpent s_spent;
	double gpu = g_render_spent.gpu - s_spent.gpu, picture = g_render_spent.picture - s_spent.picture;
	s_spent.gpu += gpu;
	s_spent.picture += picture;
	s_frames += frames;
	s_late += late;
	s_work += work;
	if (frames) {
		port_log("frames: %u, %.1f ms of work each, %.1f at most, %u late; waiting %s", frames, work / frames,
		         g_frame_load.most, late, g_frame_wait.busy ? "busy" : "asleep");
		if (gpu > 0.0) port_log("; the GPU %.1f ms each, %.1f waiting for a picture to show it in", gpu / frames, picture / frames);
		if (leftOut) port_log(", %u left out for the screen to catch up", leftOut);
		if (c.n) {
			char governor[32];
			if (!os_cpu_file(g_frame_load.core, "scaling_governor", governor, sizeof governor)) strcpy(governor, "?");
			port_log("; clock %.2f GHz (%.2f to %.2f, %s)", c.sum / c.n, c.least, c.most, governor);
		}
		port_log("\n");
	}
	g_frame_load.most = 0.0;
}

DWORD WINAPI Watch(void *) {
	LARGE_INTEGER freq, was, now;
	double minute = 0.0;
	long swaps = host_swap_count(), minuteSwaps = swaps;
	int reports = 0;
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&was);
	Measure();
	for (int i = 0; i < s_loads; i++) s_load[i].minute = 0.0;
	for (int n = 1;; n++) {
		Clock clock;
		WatchClock(&clock);
		ReportFrames(clock);
		Measure();
		QueryPerformanceCounter(&now);
		double ms = (double)(now.QuadPart - was.QuadPart) * 1000.0 / (double)freq.QuadPart;
		long shown = host_swap_count();
		was = now;
		minute += ms;
		for (int i = 0; i < s_loads && reports < 20; i++) {
			if (s_load[i].window < 0.85 * ms) continue;
			port_log("busy thread: %s, %.0f%% of a core for %.0f s, at %.1f frames a second\n", s_load[i].name,
			         s_load[i].window * 100.0 / ms, ms / 1000.0, (double)(shown - swaps) * 1000.0 / ms);
			Look(s_load[i]);
			reports++;
		}
		swaps = shown;
		if (n % kWindows == 0) {
			port_log("threads, %% of a core at %.1f frames a second:", (double)(shown - minuteSwaps) * 1000.0 / minute);
			for (int i = 0; i < s_loads; i++) {
				if (s_load[i].minute >= 0.02 * minute) port_log(" %s %.0f,", s_load[i].name, s_load[i].minute * 100.0 / minute);
				s_load[i].minute = 0.0;
			}
			port_log(" %d threads\n", s_loads);
			port_log("frame waits: %s, ended %.2f ms ahead and the rest yielded; %.2f ms late at most\n",
			         g_frame_wait.timer ? "a high-resolution timer" : "Sleep", g_frame_wait.early, g_frame_wait.late);
			g_frame_wait.late = 0.0;
			minute = 0.0;
			minuteSwaps = shown;
		}
	}
	return 0;
}

} // namespace

// Called from the main thread
extern "C" void host_thread_load_init(void) {
	s_mainId = GetCurrentThreadId();
	HANDLE thread = CreateThread(NULL, 0, Watch, NULL, 0, NULL);
	if (thread) CloseHandle(thread);
}
