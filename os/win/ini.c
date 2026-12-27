/* os/win/ini.c -- jsrf_rewired.ini on Windows: the profile functions, by the wide names (the A ones take the
   game's Xbox paths: host_paths.cpp). */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../os.h"

static WCHAR s_ini[MAX_PATH];

static void Wide(const char *s, WCHAR *w, int n) { MultiByteToWideChar(CP_ACP, 0, s, -1, w, n); }

void os_ini_start(const char *defaults, int size)
{
    static const WCHAR kName[] = L"jsrf_rewired.ini", kOld[] = L"jsrf_port.ini";
    WCHAR old[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, s_ini, MAX_PATH);
    WCHAR *slash = NULL, *p;
    HANDLE h;
    for (p = s_ini; n && *p; p++)
        if (*p == L'\\')
            slash = p;
    if (!slash) {
        s_ini[0] = 0;
        return;
    }
    CopyMemory(slash + 1, kName, sizeof kName);
    if (GetFileAttributesW(s_ini) != INVALID_FILE_ATTRIBUTES)
        return;
    /* its name up to p283: the player's settings, taken over */
    lstrcpynW(old, s_ini, (int)(slash - s_ini) + 2);
    if (lstrlenW(old) + (int)(sizeof kOld / sizeof *kOld) <= MAX_PATH && lstrcatW(old, kOld) && MoveFileW(old, s_ini))
        return;
    h = CreateFileW(s_ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD done;
        WriteFile(h, defaults, (DWORD)size, &done, NULL);
        CloseHandle(h);
    }
}

int os_ini_ready(void) { return s_ini[0] != 0; }

void os_ini_get(const char *section, const char *key, const char *otherwise, char *out, int size)
{
    WCHAR s[32], k[32], d[64], v[256];
    Wide(section, s, 32);
    Wide(key, k, 32);
    Wide(otherwise, d, 64);
    GetPrivateProfileStringW(s, k, d, v, (DWORD)(size < 256 ? size : 256), s_ini);
    if (!WideCharToMultiByte(CP_ACP, 0, v, -1, out, size, NULL, NULL))
        out[0] = 0;
}

int os_ini_set(const char *section, const char *key, const char *value)
{
    WCHAR s[32], k[32], v[256];
    if (!s_ini[0])
        return 0;
    Wide(section, s, 32);
    Wide(key, k, 32);
    Wide(value, v, 256);
    return WritePrivateProfileStringW(s, k, v, s_ini) != 0;
}
