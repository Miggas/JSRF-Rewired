/* os/linux/text.c -- Win32's and Visual C++'s text functions on Linux, with what the game's code counts on
   where the C library here differs */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <windows.h>

/* At most 1024 characters with the 0, as in Win32. Made apart, then copied: out may be among the arguments
   (the stage loader's wsprintf(path, "%s%02d.dat", path, n)), and vsnprintf empties it before it reads them */
int WINAPI wvsprintfA(LPSTR out, LPCSTR format, va_list args)
{
	char text[1024];
	int n = vsnprintf(text, sizeof text, format, args);
	if (n < 0)
		n = 0, text[0] = 0;
	else if (n >= (int)sizeof text)
		n = sizeof text - 1;
	memcpy(out, text, (size_t)n + 1);
	return n;
}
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
