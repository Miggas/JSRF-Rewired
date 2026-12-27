/* os/linux/misc.c -- the small Win32 and Visual C++ functions the game's code calls, for the Linux build, and
   the system's side of os/os.h that has no file of its own. */
#define _GNU_SOURCE
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <unistd.h>
#include <windows.h>
#include "../os.h"
#include "../../host/port_log.h"

/* ---- the C library's own variables, by the linker's table of addresses (include/stdio.h). In ecx: the
   linker tells this use of the table from the usual one, on top of a register, by the instruction, and
   eax has one of its own ---- */
const int _IO_stdin_used = 0x20001;         /* (build_port.sh) */
FILE *port_stderr(void) { FILE **at; __asm__("movl stderr@GOT, %0" : "=c"(at)); return *at; }
FILE *port_stdout(void) { FILE **at; __asm__("movl stdout@GOT, %0" : "=c"(at)); return *at; }

/* ---- os/os.h ---- */
const char *os_name(void) { return "Linux"; }
void os_start(void)
{
	SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");      /* Ctrl+C in a terminal ends the program */
	SDL_SetHint(SDL_HINT_APP_NAME, "JSRF Rewired");
	if (chdir(os_program_dir()) != 0)     /* the shaders and photos kept go beside the program, wherever it is started */
		port_log("the program's folder can't be entered\n");
}
void os_tell(const char *title, const char *text)
{
	port_log("%s\n", text);
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, NULL);
}
int os_screen_size(int *w, int *h)
{
	SDL_DisplayMode m;
	if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0 || SDL_GetDesktopDisplayMode(0, &m) != 0)
		return 0;
	*w = m.w;
	*h = m.h;
	return 1;
}
void os_setenv(const char *name, const char *value) { setenv(name, value, 1); }

/* ---- memory. Each block of VirtualAlloc's is mapped with its size in the page before it ---- */
#define PAGE 4096u
LPVOID WINAPI VirtualAlloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect)
{
	const size_t all = ((size + PAGE - 1) & ~(size_t)(PAGE - 1)) + PAGE;
	char *p;
	(void)protect;
	if (address != NULL)              /* (committing what was reserved, which here is there already) */
		return type & MEM_COMMIT ? address : NULL;
	p = mmap(NULL, all, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED) {
		SetLastError(ERROR_NOT_ENOUGH_MEMORY);
		return NULL;
	}
	*(size_t *)p = all;
	return p + PAGE;
}
BOOL WINAPI VirtualFree(LPVOID address, SIZE_T size, DWORD type)
{
	char *p = (char *)address - PAGE;
	(void)size;
	if (address == NULL) {
		SetLastError(ERROR_INVALID_PARAMETER);
		return FALSE;
	}
	return type & MEM_RELEASE ? munmap(p, *(size_t *)p) == 0 : TRUE;
}
BOOL WINAPI VirtualProtect(LPVOID address, SIZE_T size, DWORD protect, PDWORD old)
{
	(void)address; (void)size; (void)protect;     /* the game only asks for uncached memory */
	if (old != NULL)
		*old = PAGE_READWRITE;
	return TRUE;
}
HGLOBAL WINAPI GlobalAlloc(UINT flags, SIZE_T bytes) { return flags & GMEM_ZEROINIT ? calloc(1, bytes ? bytes : 1) : malloc(bytes ? bytes : 1); }
HGLOBAL WINAPI GlobalFree(HGLOBAL mem) { free(mem); return NULL; }
HLOCAL WINAPI LocalFree(HLOCAL mem) { free(mem); return NULL; }
HANDLE WINAPI GetProcessHeap(void) { return (HANDLE)1; }
LPVOID WINAPI HeapAlloc(HANDLE heap, DWORD flags, SIZE_T bytes) { (void)heap; return flags & HEAP_ZERO_MEMORY ? calloc(1, bytes ? bytes : 1) : malloc(bytes ? bytes : 1); }
BOOL WINAPI HeapFree(HANDLE heap, DWORD flags, LPVOID mem) { (void)heap; (void)flags; free(mem); return TRUE; }
BOOL WINAPI HeapDestroy(HANDLE heap) { (void)heap; return TRUE; }

/* ---- text ---- */
int WINAPI wvsprintfA(LPSTR out, LPCSTR format, va_list args) { return vsnprintf(out, 1024, format, args); }   /* 1024: Win32's own limit */
int __cdecl wsprintfA(LPSTR out, LPCSTR format, ...)
{
	va_list args;
	int n;
	va_start(args, format);
	n = wvsprintfA(out, format, args);
	va_end(args);
	return n;
}
LPSTR WINAPI lstrcatA(LPSTR to, LPCSTR from) { return strcat(to, from); }
LPSTR WINAPI lstrcpyA(LPSTR to, LPCSTR from) { return strcpy(to, from); }
int WINAPI lstrcmpA(LPCSTR a, LPCSTR b) { return strcmp(a, b); }
int WINAPI lstrcmpiA(LPCSTR a, LPCSTR b) { return strcasecmp(a, b); }
int WINAPI lstrlenA(LPCSTR s) { return s != NULL ? (int)strlen(s) : 0; }
void WINAPI OutputDebugStringA(LPCSTR text) { (void)text; }
int __cdecl _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
int __cdecl _strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }
/* Visual C++'s: -1 and no 0 at the end when it doesn't fit */
int __cdecl _vsnprintf(char *out, size_t n, const char *format, va_list args)
{
	char small[512], *text = small;
	va_list again;
	int all;
	va_copy(again, args);
	all = vsnprintf(small, sizeof small, format, args);
	if (all >= (int)sizeof small && (text = malloc((size_t)all + 1)) != NULL)
		vsnprintf(text, (size_t)all + 1, format, again);
	va_end(again);
	if (all < 0 || text == NULL)
		return -1;
	memcpy(out, text, (size_t)all < n ? (size_t)all + 1 : n);
	if (text != small)
		free(text);
	return (size_t)all <= n ? all : -1;
}
int __cdecl _snprintf(char *out, size_t n, const char *format, ...)
{
	va_list args;
	int r;
	va_start(args, format);
	r = _vsnprintf(out, n, format, args);
	va_end(args);
	return r;
}
char *__cdecl _gcvt(double value, int digits, char *out) { return gcvt(value, digits, out); }

/* ---- the rest ---- */
HMODULE WINAPI GetModuleHandleA(LPCSTR name)
{
	extern char __executable_start[];
	return name == NULL ? (HMODULE)__executable_start : NULL;
}
BOOL WINAPI SetRect(LPRECT r, int left, int top, int right, int bottom)
{
	r->left = left;
	r->top = top;
	r->right = right;
	r->bottom = bottom;
	return TRUE;
}
BOOL WINAPI CopyRect(LPRECT to, const RECT *from) { *to = *from; return TRUE; }
