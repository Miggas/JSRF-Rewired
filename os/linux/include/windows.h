/* os/linux/include/windows.h -- the Linux build's Win32: the types and functions the game's code and the
   host's shared files use, and no others. Written for the port from the documented interface; the
   functions are os/linux's own (threads.c, files.c, memory.c, ini.c, misc.c). The structures keep
   Win32's layout, as the game holds them inside its own objects (tools/layouts.py compares them). */
#ifndef PORT_WINDOWS_H
#define PORT_WINDOWS_H

#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>

#define WINAPI      __stdcall
#define APIENTRY    __stdcall
#define CALLBACK    __stdcall
#define STDMETHODCALLTYPE __stdcall
#define FORCEINLINE static inline __attribute__((always_inline))
#define CONST const
#define VOID  void
#define IN
#define OUT
#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif
#define DECLSPEC_ALIGN(n) __attribute__((aligned(n)))
#define UNREFERENCED_PARAMETER(p) ((void)(p))

/* ---- types ---- */
typedef int            BOOL, INT, *PINT, *LPINT, *LPBOOL, *PBOOL;
typedef unsigned int   UINT, *PUINT, *LPUINT;
typedef char           CHAR, *PCHAR, *LPSTR, *PSTR;
typedef const char    *LPCSTR, *PCSTR, *LPCTSTR;
typedef char           TCHAR, *LPTSTR;
typedef signed char    INT8;
typedef unsigned char  BYTE, UCHAR, UINT8, BOOLEAN, *PBYTE, *LPBYTE, *PUCHAR;
typedef short          SHORT, INT16, *PSHORT;
typedef unsigned short WORD, USHORT, UINT16, ATOM, *PWORD, *LPWORD, *PUSHORT;
typedef long           LONG, *PLONG, *LPLONG, HRESULT;
typedef unsigned long  DWORD, ULONG, *PDWORD, *LPDWORD, *PULONG;
typedef int            INT32;
typedef unsigned int   UINT32;
typedef float          FLOAT, *PFLOAT;
typedef long long           LONGLONG, INT64;
typedef unsigned long long  ULONGLONG, DWORDLONG, UINT64;
typedef int            INT_PTR;
typedef unsigned int   UINT_PTR;
typedef long           LONG_PTR;
typedef unsigned long  ULONG_PTR, DWORD_PTR, SIZE_T, *PSIZE_T, *PULONG_PTR;
typedef long           SSIZE_T;
typedef unsigned short WCHAR, *PWSTR, *LPWSTR, *PWCHAR;
typedef const unsigned short *LPCWSTR, *PCWSTR;
typedef void          *PVOID, *LPVOID, *HANDLE, *HGLOBAL, *HLOCAL, **PHANDLE, **LPHANDLE;
typedef const void    *LPCVOID, *PCVOID;
typedef UINT_PTR       WPARAM;
typedef LONG_PTR       LPARAM, LRESULT;
typedef struct HWND__ *HWND;
typedef struct HINSTANCE__ *HINSTANCE, *HMODULE;
typedef int (WINAPI *FARPROC)(void);

typedef union _LARGE_INTEGER {
	struct { DWORD LowPart; LONG HighPart; };
	struct { DWORD LowPart; LONG HighPart; } u;
	LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef union _ULARGE_INTEGER {
	struct { DWORD LowPart, HighPart; };
	struct { DWORD LowPart, HighPart; } u;
	ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;
typedef struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;
typedef struct _SYSTEMTIME {
	WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;
typedef struct tagPOINT { LONG x, y; } POINT, *PPOINT, *LPPOINT;
typedef struct tagSIZE { LONG cx, cy; } SIZE;
typedef struct tagRECT { LONG left, top, right, bottom; } RECT, *PRECT, *LPRECT;
typedef const RECT *LPCRECT;
typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;

#define MAX_PATH 260
#define MAKEWORD(a, b)  ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
#define MAKELONG(a, b)  ((LONG)(((WORD)(a)) | ((DWORD)((WORD)(b))) << 16))
#define LOWORD(l) ((WORD)((DWORD_PTR)(l) & 0xFFFF))
#define HIWORD(l) ((WORD)((DWORD_PTR)(l) >> 16))
#define LOBYTE(w) ((BYTE)((DWORD_PTR)(w) & 0xFF))
#define HIBYTE(w) ((BYTE)((DWORD_PTR)(w) >> 8 & 0xFF))
#define ZeroMemory(p, n)    __builtin_memset((p), 0, (n))
#define FillMemory(p, n, v) __builtin_memset((p), (v), (n))
#define CopyMemory(d, s, n) __builtin_memcpy((d), (s), (n))

/* ---- results and errors ---- */
#define _HRESULT_TYPEDEF_(x) ((HRESULT)x)
#define S_OK                    ((HRESULT)0L)
#define S_FALSE                 ((HRESULT)1L)
#define E_UNEXPECTED            _HRESULT_TYPEDEF_(0x8000FFFF)
#define E_NOTIMPL               _HRESULT_TYPEDEF_(0x80004001)
#define E_NOINTERFACE           _HRESULT_TYPEDEF_(0x80004002)
#define E_POINTER               _HRESULT_TYPEDEF_(0x80004003)
#define E_ABORT                 _HRESULT_TYPEDEF_(0x80004004)
#define E_FAIL                  _HRESULT_TYPEDEF_(0x80004005)
#define E_PENDING               _HRESULT_TYPEDEF_(0x8000000A)
#define E_HANDLE                _HRESULT_TYPEDEF_(0x80070006)
#define E_OUTOFMEMORY           _HRESULT_TYPEDEF_(0x8007000E)
#define E_INVALIDARG            _HRESULT_TYPEDEF_(0x80070057)
#define E_ACCESSDENIED          _HRESULT_TYPEDEF_(0x80070005)
#define TYPE_E_BUFFERTOOSMALL   _HRESULT_TYPEDEF_(0x80028016)
#define CLASS_E_NOAGGREGATION   _HRESULT_TYPEDEF_(0x80040110)
#define CLASS_E_CLASSNOTAVAILABLE _HRESULT_TYPEDEF_(0x80040111)
#define CO_E_NOTINITIALIZED     _HRESULT_TYPEDEF_(0x800401F0)
#define CO_E_ALREADYINITIALIZED _HRESULT_TYPEDEF_(0x800401F1)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr)    (((HRESULT)(hr)) < 0)
#define FACILITY_WIN32 7
#define FACILITY_ITF   4
#define MAKE_HRESULT(s, f, c) ((HRESULT)(((unsigned long)(s) << 31) | ((unsigned long)(f) << 16) | ((unsigned long)(c))))
#ifdef __cplusplus
static inline HRESULT HRESULT_FROM_WIN32(unsigned long x) { return (HRESULT)x <= 0 ? (HRESULT)x : (HRESULT)((x & 0xFFFF) | 0x80070000); }
#else
#define HRESULT_FROM_WIN32(x) ((HRESULT)(x) <= 0 ? (HRESULT)(x) : (HRESULT)(((x) & 0xFFFF) | 0x80070000))
#endif

#define ERROR_SUCCESS                0L
#define NO_ERROR                     0L
#define ERROR_FILE_NOT_FOUND         2L
#define ERROR_PATH_NOT_FOUND         3L
#define ERROR_ACCESS_DENIED          5L
#define ERROR_INVALID_HANDLE         6L
#define ERROR_NOT_ENOUGH_MEMORY      8L
#define ERROR_OUTOFMEMORY           14L
#define ERROR_NO_MORE_FILES         18L
#define ERROR_READ_FAULT            30L
#define ERROR_HANDLE_EOF            38L
#define ERROR_FILE_EXISTS           80L
#define ERROR_CANNOT_MAKE           82L
#define ERROR_INVALID_PARAMETER     87L
#define ERROR_INVALID_ADDRESS       487L
#define ERROR_DISK_FULL            112L
#define ERROR_INSUFFICIENT_BUFFER  122L
#define ERROR_DIR_NOT_EMPTY        145L
#define ERROR_ALREADY_EXISTS       183L
#define ERROR_IO_INCOMPLETE        996L
#define ERROR_IO_PENDING           997L
#define ERROR_DEVICE_NOT_CONNECTED 1167L
#define ERROR_NO_MATCH             1169L

#ifdef __cplusplus
extern "C" {
#endif

DWORD WINAPI GetLastError(void);
void  WINAPI SetLastError(DWORD error);

/* ---- memory ---- */
#define PAGE_NOACCESS          0x01
#define PAGE_READONLY          0x02
#define PAGE_READWRITE         0x04
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_NOCACHE           0x200
#define PAGE_WRITECOMBINE      0x400
#define MEM_COMMIT             0x1000
#define MEM_RESERVE            0x2000
#define MEM_DECOMMIT           0x4000
#define MEM_RELEASE            0x8000
#define MEM_TOP_DOWN           0x100000
#define GMEM_FIXED    0
#define GMEM_ZEROINIT 0x40
#define GPTR          (GMEM_FIXED | GMEM_ZEROINIT)
#define LPTR          GPTR
#define HEAP_ZERO_MEMORY 8
LPVOID WINAPI VirtualAlloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect);
BOOL   WINAPI VirtualFree(LPVOID address, SIZE_T size, DWORD type);
BOOL   WINAPI VirtualProtect(LPVOID address, SIZE_T size, DWORD protect, PDWORD old);
HGLOBAL WINAPI GlobalAlloc(UINT flags, SIZE_T bytes);
HGLOBAL WINAPI GlobalFree(HGLOBAL mem);
HLOCAL WINAPI LocalFree(HLOCAL mem);
HANDLE WINAPI GetProcessHeap(void);
LPVOID WINAPI HeapAlloc(HANDLE heap, DWORD flags, SIZE_T bytes);
BOOL   WINAPI HeapFree(HANDLE heap, DWORD flags, LPVOID mem);
BOOL   WINAPI HeapDestroy(HANDLE heap);

/* ---- threads, events, locks, time ---- */
#define INFINITE 0xFFFFFFFF
#define WAIT_OBJECT_0       0L
#define WAIT_ABANDONED      0x80L
#define WAIT_ABANDONED_0    0x80L
#define WAIT_IO_COMPLETION  0xC0L
#define WAIT_TIMEOUT        0x102L
#define WAIT_FAILED         0xFFFFFFFFL
#define STILL_ACTIVE        0x103L
#define CREATE_SUSPENDED    4
#define THREAD_PRIORITY_IDLE          (-15)
#define THREAD_PRIORITY_LOWEST        (-2)
#define THREAD_PRIORITY_BELOW_NORMAL  (-1)
#define THREAD_PRIORITY_NORMAL        0
#define THREAD_PRIORITY_ABOVE_NORMAL  1
#define THREAD_PRIORITY_HIGHEST       2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define THREAD_PRIORITY_ERROR_RETURN  0x7FFFFFFF
#define MAXIMUM_WAIT_OBJECTS 64

typedef struct _SECURITY_ATTRIBUTES {
	DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle;
} SECURITY_ATTRIBUTES, *PSECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;
/* Win32's size; ours (threads.c) keeps its own words in it */
typedef struct _RTL_CRITICAL_SECTION {
	PVOID DebugInfo; LONG LockCount; LONG RecursionCount; HANDLE OwningThread; HANDLE LockSemaphore; ULONG_PTR SpinCount;
} CRITICAL_SECTION, RTL_CRITICAL_SECTION, *PCRITICAL_SECTION, *LPCRITICAL_SECTION;
typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID);
typedef LPTHREAD_START_ROUTINE PTHREAD_START_ROUTINE;

void   WINAPI InitializeCriticalSection(LPCRITICAL_SECTION cs);
void   WINAPI EnterCriticalSection(LPCRITICAL_SECTION cs);
BOOL   WINAPI TryEnterCriticalSection(LPCRITICAL_SECTION cs);
void   WINAPI LeaveCriticalSection(LPCRITICAL_SECTION cs);
void   WINAPI DeleteCriticalSection(LPCRITICAL_SECTION cs);
HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE start, LPVOID arg, DWORD flags, LPDWORD id);
void   WINAPI ExitThread(DWORD code) __attribute__((noreturn));
DWORD  WINAPI SuspendThread(HANDLE thread);
DWORD  WINAPI ResumeThread(HANDLE thread);
BOOL   WINAPI SetThreadPriority(HANDLE thread, int priority);
int    WINAPI GetThreadPriority(HANDLE thread);
BOOL   WINAPI SetThreadPriorityBoost(HANDLE thread, BOOL disable);
BOOL   WINAPI GetExitCodeThread(HANDLE thread, LPDWORD code);
HANDLE WINAPI GetCurrentThread(void);
DWORD  WINAPI GetCurrentThreadId(void);
HANDLE WINAPI GetCurrentProcess(void);
DWORD  WINAPI GetCurrentProcessId(void);
BOOL   WINAPI TerminateProcess(HANDLE process, UINT code);
HANDLE WINAPI CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL set, LPCSTR name);
BOOL   WINAPI SetEvent(HANDLE event);
BOOL   WINAPI ResetEvent(HANDLE event);
BOOL   WINAPI PulseEvent(HANDLE event);
DWORD  WINAPI WaitForSingleObject(HANDLE h, DWORD ms);
DWORD  WINAPI WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable);
DWORD  WINAPI WaitForMultipleObjects(DWORD count, const HANDLE *h, BOOL all, DWORD ms);
DWORD  WINAPI WaitForMultipleObjectsEx(DWORD count, const HANDLE *h, BOOL all, DWORD ms, BOOL alertable);
void   WINAPI Sleep(DWORD ms);
DWORD  WINAPI SleepEx(DWORD ms, BOOL alertable);
BOOL   WINAPI SwitchToThread(void);
BOOL   WINAPI CloseHandle(HANDLE h);
DWORD  WINAPI GetTickCount(void);
ULONGLONG WINAPI GetTickCount64(void);
BOOL   WINAPI QueryPerformanceCounter(LARGE_INTEGER *count);
BOOL   WINAPI QueryPerformanceFrequency(LARGE_INTEGER *frequency);
void   WINAPI GetLocalTime(LPSYSTEMTIME st);

FORCEINLINE LONG InterlockedIncrement(LONG volatile *p) { return __sync_add_and_fetch(p, 1); }
FORCEINLINE LONG InterlockedDecrement(LONG volatile *p) { return __sync_sub_and_fetch(p, 1); }
FORCEINLINE LONG InterlockedExchange(LONG volatile *p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
FORCEINLINE LONG InterlockedExchangeAdd(LONG volatile *p, LONG v) { return __sync_fetch_and_add(p, v); }
FORCEINLINE LONG InterlockedOr(LONG volatile *p, LONG v) { return __sync_fetch_and_or(p, v); }
FORCEINLINE LONG InterlockedAnd(LONG volatile *p, LONG v) { return __sync_fetch_and_and(p, v); }
FORCEINLINE LONG InterlockedCompareExchange(LONG volatile *p, LONG v, LONG was) { return __sync_val_compare_and_swap(p, was, v); }
FORCEINLINE PVOID InterlockedCompareExchangePointer(PVOID volatile *p, PVOID v, PVOID was) { return __sync_val_compare_and_swap(p, was, v); }
FORCEINLINE PVOID InterlockedExchangePointer(PVOID volatile *p, PVOID v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
FORCEINLINE LONGLONG InterlockedCompareExchange64(LONGLONG volatile *p, LONGLONG v, LONGLONG was) { return __sync_val_compare_and_swap(p, was, v); }
FORCEINLINE LONGLONG InterlockedExchangeAdd64(LONGLONG volatile *p, LONGLONG v) { return __sync_fetch_and_add(p, v); }

/* ---- files ---- */
#define INVALID_HANDLE_VALUE     ((HANDLE)(LONG_PTR)-1)
#define INVALID_FILE_SIZE        ((DWORD)0xFFFFFFFF)
#define INVALID_SET_FILE_POINTER ((DWORD)-1)
#define INVALID_FILE_ATTRIBUTES  ((DWORD)-1)
#define DELETE           0x00010000
#define GENERIC_READ     0x80000000
#define GENERIC_WRITE    0x40000000
#define GENERIC_ALL      0x10000000
#define FILE_READ_DATA   0x0001
#define FILE_WRITE_DATA  0x0002
#define FILE_APPEND_DATA 0x0004
#define FILE_SHARE_READ   1
#define FILE_SHARE_WRITE  2
#define FILE_SHARE_DELETE 4
#define CREATE_NEW        1
#define CREATE_ALWAYS     2
#define OPEN_EXISTING     3
#define OPEN_ALWAYS       4
#define TRUNCATE_EXISTING 5
#define FILE_BEGIN   0
#define FILE_CURRENT 1
#define FILE_END     2
#define FILE_ATTRIBUTE_READONLY  0x01
#define FILE_ATTRIBUTE_HIDDEN    0x02
#define FILE_ATTRIBUTE_SYSTEM    0x04
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_ARCHIVE   0x20
#define FILE_ATTRIBUTE_NORMAL    0x80
#define FILE_FLAG_WRITE_THROUGH   0x80000000
#define FILE_FLAG_OVERLAPPED      0x40000000
#define FILE_FLAG_NO_BUFFERING    0x20000000
#define FILE_FLAG_RANDOM_ACCESS   0x10000000
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000
typedef struct _OVERLAPPED {
	ULONG_PTR Internal, InternalHigh;
	union { struct { DWORD Offset, OffsetHigh; }; PVOID Pointer; };
	HANDLE hEvent;
} OVERLAPPED, *LPOVERLAPPED;
typedef void (WINAPI *LPOVERLAPPED_COMPLETION_ROUTINE)(DWORD error, DWORD bytes, LPOVERLAPPED ov);
typedef struct _WIN32_FIND_DATAA {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
	CHAR cFileName[MAX_PATH], cAlternateFileName[14];
} WIN32_FIND_DATAA, *PWIN32_FIND_DATAA, *LPWIN32_FIND_DATAA, WIN32_FIND_DATA;
HANDLE WINAPI CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE like);
BOOL   WINAPI ReadFile(HANDLE h, LPVOID buf, DWORD bytes, LPDWORD done, LPOVERLAPPED ov);
BOOL   WINAPI WriteFile(HANDLE h, LPCVOID buf, DWORD bytes, LPDWORD done, LPOVERLAPPED ov);
BOOL   WINAPI ReadFileEx(HANDLE h, LPVOID buf, DWORD bytes, LPOVERLAPPED ov, LPOVERLAPPED_COMPLETION_ROUTINE routine);
BOOL   WINAPI FlushFileBuffers(HANDLE h);
DWORD  WINAPI GetFileSize(HANDLE h, LPDWORD high);
DWORD  WINAPI SetFilePointer(HANDLE h, LONG to, PLONG high, DWORD from);
BOOL   WINAPI SetFilePointerEx(HANDLE h, LARGE_INTEGER to, PLARGE_INTEGER now, DWORD from);
BOOL   WINAPI SetEndOfFile(HANDLE h);
BOOL   WINAPI CopyFileA(LPCSTR from, LPCSTR to, BOOL keep);
BOOL   WINAPI MoveFileA(LPCSTR from, LPCSTR to);
BOOL   WINAPI DeleteFileA(LPCSTR name);
BOOL   WINAPI CreateDirectoryA(LPCSTR name, LPSECURITY_ATTRIBUTES sa);
BOOL   WINAPI RemoveDirectoryA(LPCSTR name);
DWORD  WINAPI GetFileAttributesA(LPCSTR name);
BOOL   WINAPI SetFileAttributesA(LPCSTR name, DWORD attributes);
HANDLE WINAPI FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data);
BOOL   WINAPI FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA data);
BOOL   WINAPI FindClose(HANDLE h);
BOOL   WINAPI GetDiskFreeSpaceExA(LPCSTR dir, PULARGE_INTEGER avail, PULARGE_INTEGER total, PULARGE_INTEGER free);

/* ---- the rest ---- */
HMODULE WINAPI GetModuleHandleA(LPCSTR name);
void WINAPI OutputDebugStringA(LPCSTR text);
int  __cdecl wsprintfA(LPSTR out, LPCSTR format, ...);
int  WINAPI wvsprintfA(LPSTR out, LPCSTR format, va_list args);
LPSTR WINAPI lstrcatA(LPSTR to, LPCSTR from);
LPSTR WINAPI lstrcpyA(LPSTR to, LPCSTR from);
int  WINAPI lstrcmpA(LPCSTR a, LPCSTR b);
int  WINAPI lstrcmpiA(LPCSTR a, LPCSTR b);
int  WINAPI lstrlenA(LPCSTR s);
BOOL WINAPI SetRect(LPRECT r, int left, int top, int right, int bottom);
BOOL WINAPI CopyRect(LPRECT to, const RECT *from);
/* Visual C++'s names for what the C library has under others */
int   __cdecl _stricmp(const char *a, const char *b);
int   __cdecl _strnicmp(const char *a, const char *b, size_t n);
int   __cdecl _snprintf(char *out, size_t n, const char *format, ...);
int   __cdecl _vsnprintf(char *out, size_t n, const char *format, va_list args);
char *__cdecl _gcvt(double value, int digits, char *out);

#ifdef __cplusplus
}
#endif

#define CreateFile          CreateFileA
#define CopyFile            CopyFileA
#define MoveFile            MoveFileA
#define DeleteFile          DeleteFileA
#define CreateDirectory     CreateDirectoryA
#define RemoveDirectory     RemoveDirectoryA
#define FindFirstFile       FindFirstFileA
#define FindNextFile        FindNextFileA
#define GetFileAttributes   GetFileAttributesA
#define SetFileAttributes   SetFileAttributesA
#define GetDiskFreeSpaceEx  GetDiskFreeSpaceExA
#define CreateEvent         CreateEventA
#define GetModuleHandle     GetModuleHandleA
#define OutputDebugString   OutputDebugStringA
#define wsprintf  wsprintfA
#define wvsprintf wvsprintfA
#define lstrcat   lstrcatA
#define lstrcpy   lstrcpyA
#define lstrcmp   lstrcmpA
#define lstrcmpi  lstrcmpiA
#define lstrlen   lstrlenA

/* ---- the keys the host reads (render/window.c keeps them by these codes) ---- */
#define VK_BACK   0x08
#define VK_RETURN 0x0D
#define VK_SHIFT  0x10
#define VK_ESCAPE 0x1B
#define VK_SPACE  0x20
#define VK_LEFT   0x25
#define VK_UP     0x26
#define VK_RIGHT  0x27
#define VK_DOWN   0x28
#define VK_F9     0x78

/* ---- interface ids ---- */
#ifndef GUID_DEFINED
#define GUID_DEFINED
typedef struct _GUID { unsigned long Data1; unsigned short Data2, Data3; unsigned char Data4[8]; } GUID, IID, CLSID, *LPGUID;
#endif
#ifdef __cplusplus
#define EXTERN_C       extern "C"
#define REFGUID const GUID &
#define REFIID  const IID &
#define REFCLSID const CLSID &
static inline int IsEqualGUID(REFGUID a, REFGUID b) { return !__builtin_memcmp(&a, &b, sizeof(GUID)); }
static inline bool operator==(REFGUID a, REFGUID b) { return !!IsEqualGUID(a, b); }
static inline bool operator!=(REFGUID a, REFGUID b) { return !IsEqualGUID(a, b); }
#define DECLSPEC_NOVTABLE
#else
#define EXTERN_C       extern
#define REFGUID const GUID *
#define REFIID  const IID *
#define REFCLSID const CLSID *
#define IsEqualGUID(a, b) (!__builtin_memcmp((a), (b), sizeof(GUID)))
#endif
#define IsEqualIID IsEqualGUID
#ifdef INITGUID
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
	EXTERN_C const GUID name; EXTERN_C const GUID name = { l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }
#else
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) EXTERN_C const GUID name
#endif
EXTERN_C const GUID GUID_NULL;

#endif
