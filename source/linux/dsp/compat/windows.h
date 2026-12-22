/* FxSound for Linux - minimal Win32 shim for the original DSP engine. AGPL-3.0. */
#ifndef PT_COMPAT_WINDOWS_H
#define PT_COMPAT_WINDOWS_H
#include "pt_prelude.h"

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD; /* 32-bit: long is int here */
typedef uint64_t DWORD_PTR;
typedef int LONG;
/* Engine uses __int64 only for a demo-counter seed and in unused declarations ("unsigned __int64"),
 * and "long long" cannot be spelled while long is a macro: 32-bit is enough here. */
#define __int64 long
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef void *HWND;
typedef const wchar_t *LPCTSTR;
typedef void *LPSECURITY_ATTRIBUTES;
typedef void *HANDLE;
typedef void *HINSTANCE;
typedef void *HMODULE;
typedef char *LPSTR;
typedef const wchar_t *LPCWSTR;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef union { struct { DWORD LowPart; LONG HighPart; } u; int64_t QuadPart; } LARGE_INTEGER;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define FAR
#define S_OK 0
#define MB_OK 0
#define MB_ICONERROR 0
#define MB_ICONINFORMATION 0
#define MB_TASKMODAL 0
#define MB_TOPMOST 0

/* No UI on Linux: message boxes are silent, debugger hooks are no-ops. */
static inline int MessageBoxA(void *, const char *, const char *, int) { return 0; }
static inline int MessageBoxW(void *, const wchar_t *, const wchar_t *, int) { return 0; }
#define MessageBox MessageBoxW
#define IsDebuggerPresent() 1
#define DebugBreak() ((void)0)
#define Sleep(ms) ((void)0)
#define FreeLibrary(h) ((void)0)
static inline int QueryPerformanceCounter(LARGE_INTEGER *p) { p->u.LowPart = 1; return 1; } /* writes 4 bytes: callers pass &__int64 */

#define _wtoi(s) ((int)wcstol((s), NULL, 10))
#define _wtol(s) ((int)wcstol((s), NULL, 10))
#define _wtof(s) wcstod((s), NULL)
#define _wcsicmp wcscasecmp
#define _stricmp strcasecmp

#ifdef __cplusplus
/* MS swprintf: %s means wchar_t*, the size argument is optional, long is 32-bit.
 * pt_vswprintf rewrites the format for glibc (stack only, no allocation). */
int pt_vswprintf(wchar_t *buf, size_t n, const wchar_t *fmt, va_list ap);
static inline int pt_swprintf(wchar_t *b, const wchar_t *f, ...)
{ va_list ap; va_start(ap, f); int r = pt_vswprintf(b, 4096, f, ap); va_end(ap); return r; }
static inline int pt_swprintf(wchar_t *b, size_t n, const wchar_t *f, ...)
{ va_list ap; va_start(ap, f); int r = pt_vswprintf(b, n, f, ap); va_end(ap); return r; }
#define swprintf pt_swprintf
#endif
#endif
