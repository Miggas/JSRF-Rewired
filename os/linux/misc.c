/* os/linux/misc.c -- the small Win32 and Visual C++ functions the game's code calls, for the Linux build, and
   the system's side of os/os.h that has no file of its own. */
#define _GNU_SOURCE
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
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
