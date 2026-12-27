/* os/win/threads.cpp -- what Windows tells of the program's threads, for host/thread_load.cpp. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include "../os.h"

extern "C" {
// the ADX library's threads (jet2/src/CRI/adx_mwin.c)
void __stdcall adxm_safe_proc(void);
void __stdcall AdxmVsyncProc(void);
void __stdcall AdxmVsyncProc2_MAYBE(void);
void __stdcall adxm_mwidle_proc(void);
}

namespace {

// An address as module+offset
void Where(DWORD a, char * out, size_t size) {
	HMODULE module = NULL;
	char path[MAX_PATH];
	if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)a, &module) ||
	    module == GetModuleHandleA(NULL)) {
		snprintf(out, size, "%s+%08lx", module ? "exe" : "?", module ? a - (DWORD)module : a);
		return;
	}
	GetModuleFileNameA(module, path, sizeof path);
	const char * file = strrchr(path, '\\');
	snprintf(out, size, "%s+%lx", file ? file + 1 : path, a - (DWORD)module);
}

void Name(HANDLE thread, char * out, size_t size) {
	typedef HRESULT (WINAPI * GetDescription)(HANDLE, PWSTR *);
	typedef LONG (NTAPI * Query)(HANDLE, int, PVOID, ULONG, PULONG);
	GetDescription describe = (GetDescription)GetProcAddress(GetModuleHandleA("kernel32"), "GetThreadDescription");
	PWSTR text = NULL;
	if (describe && SUCCEEDED(describe(thread, &text)) && text) {
		int n = text[0] ? WideCharToMultiByte(CP_UTF8, 0, text, -1, out, (int)size, NULL, NULL) : 0;
		LocalFree(text);
		if (n > 0) return;
	}
	DWORD start = 0;
	Query query = (Query)GetProcAddress(GetModuleHandleA("ntdll"), "NtQueryInformationThread");
	if (query) query(thread, 9, &start, sizeof start, NULL);   // the address it was started at
	static const struct { void (__stdcall * proc)(void); const char * name; } kKnown[] = {
		{ adxm_safe_proc, "adx safe" }, { AdxmVsyncProc, "adx vsync" },
		{ AdxmVsyncProc2_MAYBE, "adx vsync 2" }, { adxm_mwidle_proc, "adx idle" },
	};
	for (const auto & known : kKnown) {
		if ((DWORD)known.proc == start) {
			snprintf(out, size, "%s", known.name);
			return;
		}
	}
	Where(start, out, size);
}

} // namespace

extern "C" {

void os_threads(OsThread each, void * context) {
	HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
	if (all == INVALID_HANDLE_VALUE) return;
	THREADENTRY32 entry;
	entry.dwSize = sizeof entry;
	for (BOOL more = Thread32First(all, &entry); more; more = Thread32Next(all, &entry)) {
		if (entry.th32OwnerProcessID != GetCurrentProcessId()) continue;
		HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
		if (!thread) continue;
		FILETIME made, ended, kernel, user;
		if (GetThreadTimes(thread, &made, &ended, &kernel, &user))
			each(context, entry.th32ThreadID, ((ULONGLONG)kernel.dwHighDateTime << 32 | kernel.dwLowDateTime) +
			                                  ((ULONGLONG)user.dwHighDateTime << 32 | user.dwLowDateTime));
		CloseHandle(thread);
	}
	CloseHandle(all);
}

void os_thread_name(uint32_t id, char * out, int size) {
	out[0] = 0;
	HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, id);
	if (!thread) return;
	Name(thread, out, (size_t)size);
	CloseHandle(thread);
}

// Nothing is logged or allocated while it is stopped
int os_thread_looks(uint32_t id, uint32_t * at, int count) {
	int looks = 0;
	HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
	if (!thread) return 0;
	for (int n = 0; n < count; n++) {
		CONTEXT c;
		memset(&c, 0, sizeof c);
		c.ContextFlags = CONTEXT_CONTROL;
		if (SuspendThread(thread) == (DWORD)-1) break;
		BOOL got = GetThreadContext(thread, &c);
		ResumeThread(thread);
		if (got) at[looks++] = c.Eip;
		Sleep(2);
	}
	CloseHandle(thread);
	return looks;
}

void os_place_name(uint32_t at, char * out, int size) { Where(at, out, (size_t)size); }

// (Wine's Z: drive is the system's root)
int os_cpu_file(unsigned core, const char * file, char * out, int size) {
	static int s_wine = -1;
	if (s_wine < 0) s_wine = GetProcAddress(GetModuleHandleA("ntdll"), "wine_get_version") != NULL;
	if (!s_wine) return 0;
	char path[96];
	snprintf(path, sizeof path, "Z:\\sys\\devices\\system\\cpu\\cpu%u\\cpufreq\\%s", core, file);
	FILE * f = fopen(path, "rb");
	if (!f) return 0;
	size_t n = fread(out, 1, (size_t)size - 1, f);
	fclose(f);
	out[n] = 0;
	out[strcspn(out, "\r\n")] = 0;
	return n > 0;
}

}
