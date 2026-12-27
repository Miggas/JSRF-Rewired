/* tools/os_test/test.c -- os/linux on its own (run.sh): threads, events, waits, suspending, reads that end
   later, critical sections, file names, the ini file and the record of written pages. */
#include <windows.h>
#include <xmmintrin.h>
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../../os/os.h"

static int s_bad, s_checks;
#define CHECK(x) do { s_checks++; if (!(x)) { s_bad++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
void port_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); }
void os_tell(const char *t, const char *x) { printf("%s: %s\n", t, x); }
void host_paths_init(void);

/* ---- a counter that a lock guards, by many threads ---- */
static CRITICAL_SECTION s_cs;
static int s_count;
static volatile LONG s_go;
static DWORD WINAPI count(LPVOID n)
{
	int i;
	for (i = 0; i < 200000; i++) {
		EnterCriticalSection(&s_cs);
		EnterCriticalSection(&s_cs);
		s_count++;
		LeaveCriticalSection(&s_cs);
		LeaveCriticalSection(&s_cs);
	}
	return (DWORD)(ULONG_PTR)n;
}
/* ---- a ping between two threads by automatic events ---- */
static HANDLE s_ping, s_pong;
static DWORD WINAPI pong(LPVOID n)
{
	int i;
	for (i = 0; i < (int)(ULONG_PTR)n; i++) {
		WaitForSingleObject(s_ping, INFINITE);
		SetEvent(s_pong);
	}
	return 0;
}
/* ---- one that only counts, to be suspended ---- */
static volatile unsigned s_spins;
static volatile LONG s_stop;
static DWORD WINAPI spin(LPVOID unused) { (void)unused; while (!s_stop) s_spins++; ExitThread(77); }
static DWORD WINAPI churn(LPVOID unused)      /* and one that waits, allocates and sleeps meanwhile */
{
	HANDLE e = CreateEventA(NULL, FALSE, FALSE, NULL);
	(void)unused;
	while (!s_stop) { WaitForSingleObject(e, 0); SetEvent(e); WaitForSingleObject(e, 1); s_spins++; }
	CloseHandle(e);
	return 0;
}
static volatile LONG s_steps;
static DWORD WINAPI idle(LPVOID unused)       /* suspends itself after each step, as the music library's */
{
	(void)unused;
	while (!s_stop) { InterlockedIncrement(&s_steps); SuspendThread(GetCurrentThread()); }
	return 0;
}
static HANDLE s_blank;
static volatile LONG s_blanks;
static DWORD WINAPI on_blank(LPVOID unused)
{
	(void)unused;
	while (!s_stop) if (WaitForSingleObject(s_blank, 100) == WAIT_OBJECT_0) InterlockedIncrement(&s_blanks);
	return 0;
}

static void threads(void)
{
	HANDLE t[8], h;
	DWORD code, id, from;
	int i, n;
	InitializeCriticalSection(&s_cs);
	for (i = 0; i < 8; i++) t[i] = CreateThread(NULL, 0, count, (LPVOID)(ULONG_PTR)i, 0, &id);
	CHECK(WaitForMultipleObjects(8, t, TRUE, 60000) == WAIT_OBJECT_0);
	CHECK(s_count == 8 * 200000);
	for (i = 0; i < 8; i++) { CHECK(GetExitCodeThread(t[i], &code) && code == (DWORD)i); CloseHandle(t[i]); }

	s_ping = CreateEventA(NULL, FALSE, FALSE, NULL);
	s_pong = CreateEventA(NULL, FALSE, FALSE, NULL);
	h = CreateThread(NULL, 0, pong, (LPVOID)20000, 0, NULL);
	for (i = 0, n = 0; i < 20000; i++) { SetEvent(s_ping); n += WaitForSingleObject(s_pong, 5000) == WAIT_OBJECT_0; }
	CHECK(n == 20000);
	CHECK(WaitForSingleObject(h, 5000) == WAIT_OBJECT_0);
	CloseHandle(h);

	/* the ways to wait */
	CHECK(WaitForSingleObject(s_ping, 0) == WAIT_TIMEOUT);
	from = GetTickCount();
	CHECK(WaitForSingleObject(s_ping, 50) == WAIT_TIMEOUT && GetTickCount() - from >= 49);
	t[0] = s_ping; t[1] = s_pong;
	SetEvent(s_pong);
	CHECK(WaitForMultipleObjects(2, t, FALSE, 0) == WAIT_OBJECT_0 + 1);
	SetEvent(s_pong);
	CHECK(WaitForMultipleObjects(2, t, TRUE, 20) == WAIT_TIMEOUT);
	CHECK(WaitForSingleObject(s_pong, 0) == WAIT_OBJECT_0);      /* not taken by the one that failed */
	CHECK(WaitForSingleObject((HANDLE)NULL, 0) == WAIT_FAILED);
	h = CreateEventA(NULL, TRUE, TRUE, NULL);
	CHECK(WaitForSingleObject(h, 0) == WAIT_OBJECT_0 && WaitForSingleObject(h, 0) == WAIT_OBJECT_0);
	ResetEvent(h);
	CHECK(WaitForSingleObject(h, 0) == WAIT_TIMEOUT);
	CloseHandle(h);

	/* a pulse: those waiting then, and nobody after */
	s_blank = CreateEventA(NULL, TRUE, FALSE, NULL);
	for (i = 0; i < 3; i++) t[i] = CreateThread(NULL, 0, on_blank, NULL, 0, NULL);
	for (i = 0; i < 50; i++) { Sleep(4); PulseEvent(s_blank); }
	Sleep(20);
	CHECK(s_blanks == 150);
	CHECK(WaitForSingleObject(s_blank, 0) == WAIT_TIMEOUT);

	/* suspended: it stands still at once, and goes on */
	h = CreateThread(NULL, 0, spin, NULL, CREATE_SUSPENDED, NULL);
	Sleep(20);
	CHECK(s_spins == 0);
	CHECK(ResumeThread(h) == 1);
	for (i = 0, n = 0; i < 3000; i++) {
		unsigned a, b;
		if (SuspendThread(h) != 0) n++;
		a = s_spins;
		for (id = 0; id < 200; id++) __asm__ volatile("pause");
		b = s_spins;
		if (a != b) n++;
		if (ResumeThread(h) != 1) n++;
	}
	CHECK(n == 0);
	SuspendThread(h); SuspendThread(h);
	CHECK(ResumeThread(h) == 2);
	id = s_spins; Sleep(5);
	CHECK(s_spins == id);
	CHECK(ResumeThread(h) == 1);
	Sleep(20);
	CHECK(s_spins != id);
	t[3] = CreateThread(NULL, 0, churn, NULL, 0, NULL);
	for (i = 0; i < 3000; i++) { SuspendThread(t[3]); ResumeThread(t[3]); }
	t[4] = CreateThread(NULL, 0, idle, NULL, 0, NULL);
	for (i = 0; i < 200; i++) { LONG was = s_steps; Sleep(1); ResumeThread(t[4]); from = GetTickCount(); while (s_steps == was && GetTickCount() - from < 1000) ; if (s_steps == was) break; }
	CHECK(i == 200);
	s_stop = 1;
	Sleep(5); ResumeThread(t[4]);
	CHECK(WaitForSingleObject(h, 2000) == WAIT_OBJECT_0 && GetExitCodeThread(h, &code) && code == 77);
	CHECK(WaitForMultipleObjects(5, t, TRUE, 2000) == WAIT_OBJECT_0);
	CHECK(GetThreadPriority(GetCurrentThread()) == 0 && SetThreadPriority(GetCurrentThread(), 15) && GetThreadPriority((HANDLE)-2) == 15);
}

/* ---- files ---- */
static int s_done;
static DWORD s_bytes, s_error;
static void WINAPI on_read(DWORD error, DWORD bytes, LPOVERLAPPED ov) { (void)ov; s_done++; s_error = error; s_bytes = bytes; }

static void files(void)
{
	char buf[9000], back[9000];
	OVERLAPPED ov;
	WIN32_FIND_DATAA f;
	HANDLE h, e;
	DWORD n, i;
	LARGE_INTEGER to, now;
	ULARGE_INTEGER room;
	for (i = 0; i < sizeof buf; i++) buf[i] = (char)(i * 7 + i / 256);
	CHECK(CreateDirectoryA("Z:\\Media", NULL) && CreateDirectoryA("z:/media\\Stage", NULL));
	CHECK(!CreateDirectoryA("Z:\\MEDIA", NULL) && GetLastError() == ERROR_ALREADY_EXISTS);
	h = CreateFileA("Z:\\MEDIA\\sTaGe\\Stg11_00.Dat", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	CHECK(h != INVALID_HANDLE_VALUE);
	CHECK(WriteFile(h, buf, sizeof buf, &n, NULL) && n == sizeof buf);
	CHECK(GetFileSize(h, NULL) == sizeof buf);
	CHECK(SetFilePointer(h, -100, NULL, FILE_END) == sizeof buf - 100);
	CHECK(ReadFile(h, back, 200, &n, NULL) && n == 100 && !memcmp(back, buf + sizeof buf - 100, 100));
	to.QuadPart = 5;
	CHECK(SetFilePointerEx(h, to, &now, FILE_BEGIN) && now.QuadPart == 5);
	CloseHandle(h);
	CHECK(CreateFileA("Z:\\media\\stage\\none.dat", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_NOT_FOUND);
	CHECK(CreateFileA("Q:\\x", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE);
	CHECK(GetFileAttributesA("Z:\\media") == FILE_ATTRIBUTE_DIRECTORY && GetFileAttributesA("Z:\\MEDIA\\STAGE\\STG11_00.DAT") == FILE_ATTRIBUTE_NORMAL);

	/* a read that ends later: its routine runs in an alertable wait only */
	h = CreateFileA("Z:\\Media\\Stage\\stg11_00.dat", GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
	CHECK(h != INVALID_HANDLE_VALUE);
	e = CreateEventA(NULL, FALSE, FALSE, NULL);
	memset(&ov, 0, sizeof ov); memset(back, 0, sizeof back);
	ov.Offset = 1000;
	CHECK(ReadFileEx(h, back, 5000, &ov, on_read));
	Sleep(30);
	CHECK(s_done == 0);
	CHECK(SleepEx(1000, TRUE) == WAIT_IO_COMPLETION);
	CHECK(s_done == 1 && s_error == 0 && s_bytes == 5000 && !memcmp(back, buf + 1000, 5000));
	ov.Offset = 8000;
	CHECK(ReadFileEx(h, back, 5000, &ov, on_read));
	CHECK(WaitForSingleObjectEx(e, 1000, TRUE) == WAIT_IO_COMPLETION && s_bytes == 1000);
	ov.Offset = 9000;
	CHECK(!ReadFileEx(h, back, 10, &ov, on_read) && GetLastError() == ERROR_HANDLE_EOF);
	for (i = 0; i < 5000; i++) {
		ov.Offset = i;
		s_done = 0;
		if (!ReadFileEx(h, back, 2048, &ov, on_read)) break;
		while (!s_done) SleepEx(INFINITE, TRUE);
		if (s_bytes != 2048 || memcmp(back, buf + i, 2048)) break;
	}
	CHECK(i == 5000);
	CloseHandle(h);

	/* looking, copying, moving, deleting */
	CHECK(CopyFileA("Z:\\Media\\Stage\\STG11_00.dat", "Z:\\Media\\Stage\\b.dat", TRUE));
	CHECK(!CopyFileA("Z:\\Media\\Stage\\STG11_00.dat", "Z:\\Media\\Stage\\B.DAT", TRUE) && GetLastError() == ERROR_FILE_EXISTS);
	h = FindFirstFileA("Z:\\media\\STAGE\\*.DAT", &f);
	CHECK(h != INVALID_HANDLE_VALUE && !strcmp(f.cFileName, "b.dat") && f.nFileSizeLow == sizeof buf);
	CHECK(FindNextFileA(h, &f) && !strcmp(f.cFileName, "Stg11_00.Dat"));
	CHECK(!FindNextFileA(h, &f) && GetLastError() == ERROR_NO_MORE_FILES);
	CHECK(FindClose(h));
	CHECK(FindFirstFileA("Z:\\media\\stage\\*.xyz", &f) == INVALID_HANDLE_VALUE);
	CHECK(MoveFileA("Z:\\Media\\Stage\\B.dat", "Z:\\Media\\Stage\\c.dat") && !DeleteFileA("Z:\\Media\\Stage\\b.dat"));
	CHECK(!RemoveDirectoryA("Z:\\media\\stage") && GetLastError() == ERROR_DIR_NOT_EMPTY);
	CHECK(DeleteFileA("Z:\\Media\\Stage\\C.DAT") && DeleteFileA("Z:\\Media\\Stage\\stg11_00.DAT") && RemoveDirectoryA("Z:\\MEDIA\\STAGE") && RemoveDirectoryA("Z:\\MEDIA"));
	CHECK(GetDiskFreeSpaceExA("U:\\", &room, NULL, NULL) && room.QuadPart > 0 && room.QuadPart <= 4000ull << 20);
}

/* ---- the ini file ---- */
static void ini(const char *dir)
{
	static const char kText[] = "; first\r\n[video]\r\nscale=auto ; the largest\r\n; aa=x\r\naa=off\r\n\r\n[game]\r\nhud=1";
	char v[64], path[600], text[1000];
	FILE *f;
	/* the file under its old name is taken over, but never over one with the new name */
	for (int both = 0; both < 2; both++) {
		snprintf(path, sizeof path, "%sjsrf_port.ini", dir);
		f = fopen(path, "wb"); fputs(both ? "[video]\r\naa=older\r\n" : "[video]\r\naa=mine\r\n", f); fclose(f);
		os_ini_start(kText, sizeof kText - 1);
		os_ini_get("video", "aa", "?", v, sizeof v); CHECK(!strcmp(v, "mine"));
		CHECK((access(path, F_OK) == 0) == both);
	}
	remove(path);
	snprintf(path, sizeof path, "%sjsrf_rewired.ini", dir);
	remove(path);
	os_ini_start(kText, sizeof kText - 1);
	CHECK(os_ini_ready());
	os_ini_get("VIDEO", "Scale", "?", v, sizeof v); CHECK(!strcmp(v, "auto ; the largest"));
	os_ini_get("video", "aa", "?", v, sizeof v); CHECK(!strcmp(v, "off"));
	os_ini_get("game", "aa", "none", v, sizeof v); CHECK(!strcmp(v, "none"));
	os_ini_get("video", "aa", "?", v, 3); CHECK(!strcmp(v, "of"));
	CHECK(os_ini_set("video", "aa", "fxaa") && os_ini_set("video", "msaa", "4") && os_ini_set("game", "x", "2") && os_ini_set("spots", "9", "1.5 2 3"));
	snprintf(path, sizeof path, "%sjsrf_rewired.ini", dir);
	f = fopen(path, "rb"); text[f ? fread(text, 1, sizeof text - 1, f) : 0] = 0; if (f) fclose(f);
	CHECK(!strcmp(text, "; first\r\n[video]\r\nscale=auto ; the largest\r\n; aa=x\r\naa=fxaa\r\nmsaa=4\r\n\r\n[game]\r\nhud=1\r\nx=2\r\n[spots]\r\n9=1.5 2 3\r\n"));
	if (s_bad) printf("%s\n", text);
	remove(path);
}

/* ---- the record of written pages, against writes of every kind ---- */
static void pages(void)
{
	static uint32_t got[16384];
	static unsigned char want[16384];
	unsigned char *ram = (unsigned char *)0x80000000u;
	int round, i, n, wrong = 0;
	FILE *f = fopen("/dev/zero", "rb");
	const int map = os_arena_map(1);
	CHECK(map != 0);
	if (map != 2) { printf("(no record of written pages on this kernel)\n"); return; }
	CHECK(os_arena_written(got, 16384) == 0);
	for (round = 0; round < 300; round++) {
		int count = 0;
		memset(want, 0, sizeof want);
		for (i = rand() % 700; i > 0; i--) {
			const unsigned at = (unsigned)rand() % (64u << 20);
			switch (rand() % 3) {
			case 0: ram[at] = (unsigned char)i; want[at / 4096] = 1; break;
			case 1: { unsigned k = at & ~15u; _mm_stream_ps((float *)(ram + k), _mm_set1_ps(3.0f)); want[k / 4096] = 1; break; }
			default: { unsigned k = at & ~4095u, p; if (k > (63u << 20)) break; setvbuf(f, NULL, _IONBF, 0); if (fread(ram + k, 1, 12288, f) != 12288) wrong++; for (p = 0; p < 3; p++) want[k / 4096 + p] = 1; }
			}
		}
		for (i = 0; i < 16384; i++) count += want[i];
		n = os_arena_written(got, 16384);
		if (n != count) wrong++;
		for (i = 0; i < n; i++) if (!want[got[i]]) wrong++;
	}
	CHECK(wrong == 0);
	memset(ram, 1, 64u << 20);
	CHECK(os_arena_written(got, 16384) == 16384 && os_arena_written(got, 16384) == 0);
	fclose(f);
}

/* what Windows tells as an error and the game doesn't look at: things freed, closed or used once more */
static void again(void)
{
	char *a = VirtualAlloc(NULL, 300000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE), *b;
	WIN32_FIND_DATAA found;
	HANDLE e, f, h[2], first;
	DWORD code;
	int i, met = 0;
	CHECK(a != NULL && a[0] == 0 && a[299999] == 0);
	CHECK(!VirtualFree(a + 4096, 0, MEM_RELEASE));
	b = VirtualAlloc(NULL, 5000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	b[4999] = 7;
	CHECK(VirtualFree(a, 0, MEM_RELEASE));
	CHECK(!VirtualFree(a, 0, MEM_RELEASE) && GetLastError() == ERROR_INVALID_ADDRESS);
	CHECK(b[4999] == 7 && VirtualFree(b, 0, MEM_RELEASE) && !VirtualFree(NULL, 0, MEM_RELEASE));
	e = first = CreateEventA(NULL, TRUE, TRUE, NULL);
	CHECK(CloseHandle(e));
	CHECK(!CloseHandle(e) && GetLastError() == ERROR_INVALID_HANDLE);
	CHECK(!SetEvent(e) && WaitForSingleObject(e, 0) == WAIT_FAILED && !GetExitCodeThread(e, &code));
	CHECK(!CloseHandle(NULL) && !CloseHandle((HANDLE)0x12345678) && !CloseHandle((HANDLE)3));
	/* a closed one's number isn't another's: not while the game may still hold it */
	for (i = 0; i < 100000; i++) {
		e = CreateEventA(NULL, TRUE, TRUE, NULL);
		met += e == first;
		CloseHandle(e);
	}
	CHECK(!met);
	h[0] = CreateEventA(NULL, TRUE, FALSE, NULL);
	h[1] = first;
	CHECK(WaitForMultipleObjects(2, h, FALSE, 0) == WAIT_FAILED);
	CHECK(WaitForSingleObject(h[0], 0) == WAIT_TIMEOUT && CloseHandle(h[0]));
	f = CreateFileA("Z:\\again.bin", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	CHECK(f != INVALID_HANDLE_VALUE && CloseHandle(f) && !CloseHandle(f));
	CHECK(!WriteFile(f, "a", 1, &code, NULL) && GetFileSize(f, NULL) == INVALID_FILE_SIZE);
	f = FindFirstFileA("Z:\\again.bin", &found);
	CHECK(f != INVALID_HANDLE_VALUE && CloseHandle(f) && !FindNextFileA(f, &found) && !FindClose(f));
	CHECK(FindFirstFileA("Z:\\none.*", &found) == INVALID_HANDLE_VALUE);
}

static void text(void)
{
	char path[260], small[8], longest[2000], out[2000];
	/* the stage loader's: what is written is among what is read */
	wsprintfA(path, "D:\\Media\\Stage\\Stg%1d%1d_%s", 1, 0, "");
	CHECK(wsprintfA(path, "%s%02d.dat", path, 0) == 27 && !strcmp(path, "D:\\Media\\Stage\\Stg10_00.dat"));
	memset(longest, 'x', sizeof longest - 1); longest[sizeof longest - 1] = 0;
	CHECK(wsprintfA(out, "%s", longest) == 1023 && strlen(out) == 1023);
	CHECK(_snprintf(path, sizeof path, "%s.bin", "a") == 5 && !strcmp(path, "a.bin"));
	CHECK(_snprintf(path, sizeof path, "%s+%s", path, path) == 11 && !strcmp(path, "a.bin+a.bin"));
	small[3] = '#';
	CHECK(_snprintf(small, 3, "%s", "abc") == 3 && small[3] == '#' && !memcmp(small, "abc", 3));
	CHECK(_snprintf(small, 3, "%s", "abcd") == -1 && small[3] == '#');
}

int main(int argc, char **argv)
{
	(void)argc;
	host_paths_init();
	threads();
	files();
	ini(os_program_dir());
	pages();
	text();
	again();
	printf("%d checks, %d failed\n", s_checks, s_bad);
	(void)argv;
	return s_bad != 0;
}
