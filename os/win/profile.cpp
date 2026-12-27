/* host/profile.cpp -- a profile of the main thread, taken with [debug] profile=1 in jsrf_rewired.ini
   (RECOMP_PROFILE) from the pause menu's Resume until it is opened again: about 450 times a second a thread of its own stops the main one for a moment and notes where it is and
   who called it, frame by frame, with what each frame cost. All of it goes to a file next to the log,
   jsrf_profile_<when>.bin, which tools/profile.py reads with the build's .pdb.

   The callers are found by the frame pointers, which the whole program is built with. While the main
   thread is stopped nothing is called that could wait for it: no log, no memory taken.

   The file is 32-bit words. Each record starts with its kind | its words in all << 8 | 1 << 31 when
   the main thread was in the frame's wait:
     HEAD    version, then the build's name in 4 words
     MODULE  base, size, then its name in 8 words
     LOOK    us since the start, frame, eip, 4 words at esp, then the return addresses
     FRAME   us, frame, work (us), late, draws, clock (kHz), busy wait, processor, and since the start
             in us: the GPU's time, the wait for a picture, the wait for the recording thread
     NAME    address, offset, then in 10 words the function the module exports nearest before it */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../host/port_log.h"
#include "../../host/wait.h"
#include "../../host/frame_load.h"
#include "../../host/profile.h"
#include "../../render/spent.h"

extern "C" {
volatile int g_profile_on, g_profile_waits;
extern HostWait g_frame_wait;             // d3d_present.c
const char * host_version(void);          // main.cpp
}

namespace {

enum { HEAD = 1, MODULE, LOOK, FRAME, NAME };
const int      kDepth = 40;               // callers noted at most
const unsigned kBuffer = 16384;           // words
const unsigned kFrames = 256;             // frames told of and not yet written, a power of two
const DWORD    kLongest = 5 * 60 * 1000;  // ms: then it stops by itself (some 15 MB)

struct Frame { DWORD us, frame, work, late, draws, khz, busy, core, gpu, picture, thread; };

HANDLE        s_main;                     // the main thread...
NT_TIB *      s_tib;                      // ...and its stack's bounds
HANDLE        s_thread;
LARGE_INTEGER s_start, s_freq;
FILE *        s_file;
DWORD         s_buffer[kBuffer];
unsigned      s_used;
Frame         s_frames[kFrames];          // written by the main thread, read by this file's
volatile LONG s_told, s_read;             // up to where, counted up for ever
volatile LONG s_frame;                    // the one under way
struct Module { DWORD base, size; } s_module[128];
int           s_modules;
DWORD         s_exe, s_exeEnd;
DWORD         s_named[4096];              // the addresses NAME was written for (a hash table)
int           s_names;

DWORD Us() {
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return (DWORD)((now.QuadPart - s_start.QuadPart) * 1000000 / s_freq.QuadPart);
}

void Flush() {
	fwrite(s_buffer, 4, s_used, s_file);
	fflush(s_file);
	s_used = 0;
}

// Room for a record of n words after its first
DWORD * Put(DWORD kind, unsigned n) {
	if (s_used + n + 1 > kBuffer) Flush();
	DWORD * at = &s_buffer[s_used];
	at[0] = kind | (n + 1) << 8;
	s_used += n + 1;
	return at + 1;
}

void Text(DWORD * at, unsigned words, const char * text) {
	memset(at, 0, words * 4);
	strncpy((char *)at, text, words * 4 - 1);
}

void WriteModules() {
	HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
	MODULEENTRY32 m;
	s_modules = 0;
	if (all == INVALID_HANDLE_VALUE) return;
	m.dwSize = sizeof m;
	for (BOOL more = Module32First(all, &m); more && s_modules < 128; more = Module32Next(all, &m)) {
		DWORD * at = Put(MODULE, 10);
		at[0] = s_module[s_modules].base = (DWORD)m.modBaseAddr;
		at[1] = s_module[s_modules].size = m.modBaseSize;
		Text(at + 2, 8, m.szModule);
		s_modules++;
		if (m.hModule == GetModuleHandleA(NULL)) {
			s_exe = at[0];
			s_exeEnd = at[0] + at[1];
		}
	}
	CloseHandle(all);
}

// Once for each address outside the program: the nearest name its module exports
void NameOnce(DWORD a) {
	if (a - s_exe < s_exeEnd - s_exe || s_names > 3000) return;
	unsigned slot = (a * 2654435761u) >> 20;
	while (s_named[slot] && s_named[slot] != a) slot = (slot + 1) & 4095;
	if (s_named[slot]) return;
	s_named[slot] = a;
	s_names++;
	for (int i = 0; i < s_modules; i++) {
		const DWORD base = s_module[i].base;
		if (a - base >= s_module[i].size) continue;
		const IMAGE_NT_HEADERS * nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
		const IMAGE_DATA_DIRECTORY & dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
		if (!dir.VirtualAddress) return;
		const IMAGE_EXPORT_DIRECTORY * e = (const IMAGE_EXPORT_DIRECTORY *)(base + dir.VirtualAddress);
		const DWORD * functions = (const DWORD *)(base + e->AddressOfFunctions);
		const DWORD * names = (const DWORD *)(base + e->AddressOfNames);
		const WORD * numbers = (const WORD *)(base + e->AddressOfNameOrdinals);
		DWORD best = 0;
		const char * name = "?";
		for (DWORD k = 0; k < e->NumberOfNames; k++) {
			DWORD at = functions[numbers[k]];
			if (at - dir.VirtualAddress < dir.Size) continue;   // (another module's)
			if (at <= a - base && at > best) {
				best = at;
				name = (const char *)(base + names[k]);
			}
		}
		DWORD * r = Put(NAME, 12);
		r[0] = a;
		r[1] = a - base - best;
		Text(r + 2, 10, name);
		return;
	}
}

// One look. The main thread stands still between the two calls
DWORD Look() {
	static DWORD r[8 + kDepth];
	CONTEXT c;
	unsigned n = 0;
	memset(&c, 0, sizeof c);
	c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;   // (with the first alone Proton gives no Ebp)
	const DWORD from = Us();
	if (SuspendThread(s_main) == (DWORD)-1) return 0;
	const BOOL got = GetThreadContext(s_main, &c);
	const LONG frame = s_frame;
	const int waits = g_profile_waits;
	if (got) {
		const DWORD top = (DWORD)s_tib->StackBase;
		DWORD low = c.Esp, bp = c.Ebp;
		if (low >= (DWORD)s_tib->StackLimit && low < top && !(low & 3)) {
			for (int i = 0; i < 4; i++) r[i] = low + i * 4 < top ? ((const DWORD *)low)[i] : 0;
			while (n < (unsigned)kDepth && bp >= low && bp < top - 8 && !(bp & 3)) {
				r[4 + n++] = ((const DWORD *)bp)[1];
				low = bp + 8;
				bp = *(const DWORD *)bp;
			}
		} else {
			memset(r, 0, 16);
		}
	}
	ResumeThread(s_main);
	const DWORD took = Us() - from;
	if (!got) return took;
	DWORD * at = Put(LOOK, 7 + n);
	if (waits) at[-1] |= 1u << 31;
	at[0] = from;
	at[1] = frame;
	at[2] = c.Eip;
	memcpy(at + 3, r, (4 + n) * 4);
	if (!waits) NameOnce(c.Eip);
	return took;
}

DWORD WINAPI Take(void *) {
	double stopped = 0.0;
	unsigned looks = 0;
	const DWORD began = GetTickCount();
	while (g_profile_on && GetTickCount() - began < kLongest) {
		stopped += Look();
		looks++;
		while (s_read != s_told) {
			memcpy(Put(FRAME, sizeof(Frame) / 4), &s_frames[s_read & (kFrames - 1)], sizeof(Frame));
			InterlockedIncrement(&s_read);
		}
		Sleep(2);
	}
	g_profile_on = 0;
	Flush();
	fclose(s_file);
	port_log("profile: done, %u looks in %.1f s, the main thread stopped %.0f us for each\n", looks,
	         (GetTickCount() - began) / 1000.0, looks ? stopped / looks : 0.0);
	return 0;
}

void Start() {
	if (s_thread) {
		WaitForSingleObject(s_thread, 2000);
		CloseHandle(s_thread);
		s_thread = NULL;
	}
	if (!s_main) {
		DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_main,
		                THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
		s_tib = (NT_TIB *)NtCurrentTeb();
		QueryPerformanceFrequency(&s_freq);
	}
	char name[64];
	time_t now = time(NULL);
	strftime(name, sizeof name, "jsrf_profile_%Y-%m-%d_%H-%M-%S.bin", localtime(&now));
	s_file = fopen(name, "wb");
	if (!s_main || !s_file) {
		port_log("profile: %s\n", s_file ? "the main thread can't be opened" : "its file can't be made");
		if (s_file) fclose(s_file);
		return;
	}
	QueryPerformanceCounter(&s_start);
	s_used = 0;
	s_told = s_read = s_frame = 0;
	s_names = 0;
	memset(s_named, 0, sizeof s_named);
	DWORD * at = Put(HEAD, 5);
	at[0] = 1;
	Text(at + 1, 4, host_version());
	WriteModules();
	g_profile_on = 1;
	s_thread = CreateThread(NULL, 0, Take, NULL, 0, NULL);
	if (!s_thread) {
		g_profile_on = 0;
		fclose(s_file);
		return;
	}
	SetThreadPriority(s_thread, THREAD_PRIORITY_ABOVE_NORMAL);
	port_log("profile: %s\n", name);
}

} // namespace

extern "C" void host_profile_menu(int open) {
	const char * e = getenv("RECOMP_PROFILE");
	if (open) g_profile_on = 0;           // (its thread sees that and closes the file)
	else if (e && e[0] == '1') Start();
}

extern "C" void host_profile_frame(double work, int late) {
	if ((unsigned)(s_told - s_read) < kFrames) {
		Frame & f = s_frames[s_told & (kFrames - 1)];
		f.us = Us();
		f.frame = s_frame;
		f.work = (DWORD)(work * 1000.0);
		f.late = late;
		f.draws = g_frame_load.draws;
		f.khz = (DWORD)(g_frame_load.clock * 1e6);
		f.busy = g_frame_wait.busy;
		f.core = GetCurrentProcessorNumber();
		f.gpu = (DWORD)(unsigned long long)(g_render_spent.gpu * 1000.0);
		f.picture = (DWORD)(unsigned long long)(g_render_spent.picture * 1000.0);
		f.thread = (DWORD)(unsigned long long)(g_render_spent.thread * 1000.0);
		InterlockedIncrement(&s_told);
	}
	s_frame++;
}
