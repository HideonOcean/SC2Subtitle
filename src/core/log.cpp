// ---- core/log.cpp：线程安全滚动日志实现 ----
#include "log.h"

#include <cstdio>
#include <cstring>

namespace {

const DWORD kMaxLogBytes = 4u * 1024u * 1024u;

CRITICAL_SECTION g_lock;
INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
volatile LONG g_ready = 0;
HANDLE g_file = INVALID_HANDLE_VALUE;
wchar_t g_pathW[MAX_PATH] = {0};
char g_pathA[MAX_PATH] = {0};
LONGLONG g_t0 = 0;
DWORD g_bytes = 0;

BOOL CALLBACK InitLockOnce(PINIT_ONCE, PVOID, PVOID*)
{
    InitializeCriticalSection(&g_lock);
    return TRUE;
}

void EnsureLock()
{
    InitOnceExecuteOnce(&g_once, InitLockOnce, nullptr, nullptr);
}

void OpenCurrentLocked(const char* banner)
{
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
    g_file = CreateFileW(g_pathW, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    g_bytes = 0;
    if (g_file == INVALID_HANDLE_VALUE) return;
    if (banner) {
        DWORD n = 0;
        WriteFile(g_file, banner, (DWORD)strlen(banner), &n, nullptr);
        g_bytes += n;
    }
}

void RotateLocked()
{
    if (g_file == INVALID_HANDLE_VALUE) return;
    CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;

    wchar_t prev[MAX_PATH + 16];
    _snwprintf(prev, MAX_PATH + 15, L"%s.prev", g_pathW);
    prev[MAX_PATH + 15] = 0;
    DeleteFileW(prev);
    MoveFileExW(g_pathW, prev, MOVEFILE_REPLACE_EXISTING);

    OpenCurrentLocked("=== SC2Subtitle log (rotated from .prev) ===\r\n");
}

void WriteRawLocked(const char* s)
{
    if (g_file == INVALID_HANDLE_VALUE) return;
    DWORD n = 0;
    WriteFile(g_file, s, (DWORD)strlen(s), &n, nullptr);
    g_bytes += n;
}

const char* LevelChar(int lv)
{
    switch (lv) {
    case 0: return "D";
    case 1: return "I";
    case 2: return "W";
    case 3: return "E";
    default: return "I";
    }
}

} // namespace

namespace asi {
namespace log {

void Init(const wchar_t* dirW, const char* fileName)
{
    EnsureLock();
    EnterCriticalSection(&g_lock);
    if (dirW && dirW[0]) CreateDirectoryW(dirW, nullptr);

    const wchar_t* fnW = L"SC2Subtitle.log";
    if (fileName) {
        static wchar_t fnBuf[128];
        int i = 0;
        for (; fileName[i] && i < 127; ++i) fnBuf[i] = (wchar_t)(unsigned char)fileName[i];
        fnBuf[i] = 0;
        fnW = fnBuf;
    }
    _snwprintf(g_pathW, MAX_PATH - 1, L"%ls\\%ls", dirW ? dirW : L".", fnW);
    g_pathW[MAX_PATH - 1] = 0;
    WideCharToMultiByte(CP_ACP, 0, g_pathW, -1, g_pathA, sizeof(g_pathA) - 1, nullptr, nullptr);

    // 保留上一轮日志：<name>.log -> <name>.log.prev
    wchar_t prev[MAX_PATH + 16];
    _snwprintf(prev, MAX_PATH + 15, L"%ls.prev", g_pathW);
    prev[MAX_PATH + 15] = 0;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(g_pathW, GetFileExInfoStandard, &fad) &&
        (fad.nFileSizeHigh != 0 || fad.nFileSizeLow != 0)) {
        DeleteFileW(prev);
        MoveFileExW(g_pathW, prev, MOVEFILE_REPLACE_EXISTING);
    }

    g_t0 = (LONGLONG)GetTickCount64();
    OpenCurrentLocked("=== SC2Subtitle log ===\r\n");
    InterlockedExchange(&g_ready, g_file != INVALID_HANDLE_VALUE ? 1 : 0);
    LeaveCriticalSection(&g_lock);
}

void Shutdown()
{
    EnsureLock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
    InterlockedExchange(&g_ready, 0);
    LeaveCriticalSection(&g_lock);
    // 不 DeleteCriticalSection：INIT_ONCE 不能重置，保留锁才能允许 Shutdown 后再次 Init
    // （例如测试或插件重载）；进程退出时随进程回收。
}

bool Ready()
{
    return InterlockedCompareExchange(&g_ready, 0, 0) != 0;
}

const wchar_t* PathW()
{
    return g_pathW;
}

void VWrite(Level lv, const char* fmt, va_list ap)
{
    if (!Ready()) return;
    char msg[1800];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    msg[sizeof(msg) - 1] = 0;

    char line[2200];
    LONGLONG now = (LONGLONG)GetTickCount64();
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snprintf(line, sizeof(line), "[+%07lld][%02u:%02u:%02u.%03u][T=%lu][%s] %s\r\n",
              (long long)(now - g_t0), st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
              (unsigned long)GetCurrentThreadId(), LevelChar((int)lv), msg);
    line[sizeof(line) - 1] = 0;

    EnsureLock();
    EnterCriticalSection(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) {
        if (g_bytes > kMaxLogBytes) RotateLocked();
        WriteRawLocked(line);
    }
    LeaveCriticalSection(&g_lock);
    OutputDebugStringA(line);
}

void Write(Level lv, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    VWrite(lv, fmt, ap);
    va_end(ap);
}

size_t Tail(char* out, size_t cap, size_t want)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (cap < 2) return 0;
    if (want > cap - 1) want = cap - 1;

    HANDLE h = CreateFileW(g_pathW, GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) {
        CloseHandle(h);
        return 0;
    }
    LARGE_INTEGER pos;
    pos.QuadPart = (sz.QuadPart > (LONGLONG)want) ? (sz.QuadPart - (LONGLONG)want) : 0;
    SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
    DWORD n = 0;
    ReadFile(h, out, (DWORD)want, &n, nullptr);
    CloseHandle(h);
    out[n] = 0;
    return (size_t)n;
}

} // namespace log
} // namespace asi

void Log(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    asi::log::VWrite(asi::log::kInfo, fmt, ap);
    va_end(ap);
}
