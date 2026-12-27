/* os/win/pad.c -- controllers on Windows: XInput, whichever version is there. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../os.h"

typedef struct { DWORD packet; OsPad pad; } State;       /* XINPUT_STATE, whose gamepad OsPad is */
typedef struct { WORD low, high; } Vibration;
typedef DWORD (WINAPI *GetState)(DWORD, State *);
typedef DWORD (WINAPI *SetState)(DWORD, Vibration *);
static GetState s_get;
static SetState s_set;

static void load(void)
{
    static int done;
    HMODULE m;
    if (done)
        return;
    done = 1;
    m = LoadLibraryA("xinput1_4.dll");
    if (!m) m = LoadLibraryA("xinput1_3.dll");
    if (!m) m = LoadLibraryA("xinput9_1_0.dll");
    if (m) {
        s_get = (GetState)GetProcAddress(m, "XInputGetState");
        s_set = (SetState)GetProcAddress(m, "XInputSetState");
    }
}

/* XInputGetState on an empty port is slow (and has been seen to block in the driver), so a port with
   nothing on it is asked again only once a second */
int os_pad_read(unsigned port, OsPad *pad)
{
    static DWORD next[4];
    static int present[4];
    const DWORD now = GetTickCount();
    State st;
    load();
    if (!s_get || port >= 4)
        return 0;
    if (!present[port] && (int)(now - next[port]) < 0)
        return 0;
    present[port] = s_get(port, &st) == 0;
    if (!present[port])
        next[port] = now + 1000;
    else
        *pad = st.pad;
    return present[port];
}

void os_pad_rumble(unsigned port, unsigned low, unsigned high)
{
    Vibration v;
    v.low = (WORD)low;
    v.high = (WORD)high;
    load();
    if (s_set)
        s_set(port, &v);
}

const char *os_pad_kind(void)
{
    load();
    return s_get ? "XInput" : NULL;
}
