// ---- core/crash.cpp：崩溃文本报告 + MiniDump 实现 ----
#include "crash.h"
#include "log.h"

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <csignal>
#include <exception>
#include <tlhelp32.h>
#include "MinHook.h"

namespace {

typedef BOOL (WINAPI *PFN_MiniDumpWriteDump)(HANDLE, DWORD, HANDLE, DWORD, PVOID, PVOID, PVOID);
typedef struct {
    DWORD ThreadId;
    EXCEPTION_POINTERS* ExceptionPointers;
    BOOL ClientPointers;
} MD_EXCEPTION_INFO;

// MINIDUMP_TYPE 位（dbghelp 常量；MinGW 的 dbghelp.h 没有这些定义）
enum {
    kMdNormal = 0x00000000,
    kMdWithDataSegs = 0x00000001,
    kMdWithFullMemory = 0x00000002,
    kMdWithUnloadedModules = 0x00000020,
    kMdWithIndirectlyReferencedMemory = 0x00000040,
    kMdWithThreadInfo = 0x00001000,
    kMdWithModuleHeaders = 0x00080000,
    kMdIgnoreInaccessibleMemory = 0x00020000
};

PFN_MiniDumpWriteDump g_miniDump = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;
volatile LONG g_busy = 0;
volatile LONG g_installed = 0;
wchar_t g_dumpDirW[MAX_PATH] = {0};
bool g_fullMemory = false;

// ---- 接管 SetUnhandledExceptionFilter ----
// 游戏启动后会再次调用 SetUnhandledExceptionFilter() 覆盖我们的 CrashFilter
// （实测 WER 在 %LOCALAPPDATA%\CrashDumps 生成 dmp，而 system\dump 没有
// SC2Subtitle_crash_*）。这里用 MinHook 拦截该 API：记住游戏/其它模块的 filter
// 作为 chain，始终把 CrashFilter 保持在系统 filter 位置；若 hook 不可用，则启动
// 轻量守护线程每秒重装（延后重装 UEF）。不采用 VEH 写盘，避免把游戏内部
// try/except 首机会异常误当成未处理崩溃重复转储。
typedef LPTOP_LEVEL_EXCEPTION_FILTER (WINAPI *SetUEF_t)(LPTOP_LEVEL_EXCEPTION_FILTER);
static void* g_setUefOrig = nullptr;                 // MinHook trampoline
static LPTOP_LEVEL_EXCEPTION_FILTER g_appFilter = nullptr; // 游戏注册的 filter (chain)
static volatile LONG g_uefHookOk = 0;
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep);

struct ModInfo {
    DWORD base;
    DWORD size;
    char name[64];
    char path[MAX_PATH];
};

bool IsReadablePtr(const void* p, size_t n)
{
    if (!p || !n) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    size_t off = (size_t)((const unsigned char*)p - (const unsigned char*)mbi.BaseAddress);
    if (off > mbi.RegionSize) return false;
    return mbi.RegionSize - off >= n;
}

int CollectModules(ModInfo* mods, int maxMods)
{
    int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W me;
    me.dwSize = sizeof(me);
    for (BOOL ok = Module32FirstW(snap, &me); ok && n < maxMods; ok = Module32NextW(snap, &me)) {
        ModInfo& m = mods[n++];
        m.base = (DWORD)(DWORD_PTR)me.modBaseAddr;
        m.size = me.modBaseSize;
        WideCharToMultiByte(CP_ACP, 0, me.szModule, -1, m.name, sizeof(m.name) - 1, nullptr, nullptr);
        WideCharToMultiByte(CP_ACP, 0, me.szExePath, -1, m.path, sizeof(m.path) - 1, nullptr, nullptr);
    }
    CloseHandle(snap);
    return n;
}

const ModInfo* ModuleOf(DWORD addr, const ModInfo* mods, int n)
{
    for (int i = 0; i < n; ++i) {
        if (addr >= mods[i].base && addr < mods[i].base + mods[i].size) return &mods[i];
    }
    return nullptr;
}

// 在模块导出表里找 <= rva 的最近导出符号（无 PDB 时也能把 EIP/栈帧落到导出名上）
bool NearestExport(const ModInfo* m, DWORD rva, char* nameOut, size_t cap, DWORD* symRva)
{
    if (!m || m->size < 0x200 || !IsReadablePtr((const void*)m->base, sizeof(IMAGE_DOS_HEADER)))
        return false;
    const unsigned char* base = (const unsigned char*)m->base;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if (dos->e_lfanew <= 0 || dos->e_lfanew > (LONG)m->size - (LONG)sizeof(IMAGE_NT_HEADERS))
        return false;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    DWORD expRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
    DWORD expSize = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size;
    if (!expRva || expSize < sizeof(IMAGE_EXPORT_DIRECTORY)) return false;
    if (!IsReadablePtr(base + expRva, sizeof(IMAGE_EXPORT_DIRECTORY))) return false;
    const IMAGE_EXPORT_DIRECTORY* ed = (const IMAGE_EXPORT_DIRECTORY*)(base + expRva);
    DWORD count = ed->NumberOfNames;
    if (count > 20000 || !ed->AddressOfFunctions || !ed->AddressOfNames || !ed->AddressOfNameOrdinals)
        return false;
    const DWORD* funcs = (const DWORD*)(base + ed->AddressOfFunctions);
    const DWORD* names = (const DWORD*)(base + ed->AddressOfNames);
    const WORD* ords = (const WORD*)(base + ed->AddressOfNameOrdinals);
    if (!IsReadablePtr(funcs, count * 4) || !IsReadablePtr(names, count * 4) ||
        !IsReadablePtr(ords, count * 2)) return false;

    DWORD best = 0;
    const char* bestName = nullptr;
    for (DWORD i = 0; i < count; ++i) {
        WORD o = ords[i];
        if (o >= ed->NumberOfFunctions) continue;
        DWORD frva = funcs[o];
        if (frva == 0 || frva > rva) continue;
        if (frva > expRva && frva < expRva + expSize) continue; // forwarder
        if (!IsReadablePtr(base + names[i], 2)) continue;
        if (frva > best) {
            best = frva;
            bestName = (const char*)(base + names[i]);
        }
        if (frva == rva) break;
    }
    if (!bestName) return false;
    _snprintf(nameOut, cap, "%s", bestName);
    nameOut[cap - 1] = 0;
    if (symRva) *symRva = best;
    return true;
}

void FormatAddr(DWORD addr, const ModInfo* mods, int n, char* out, size_t cap)
{
    out[0] = 0;
    const ModInfo* m = ModuleOf(addr, mods, n);
    if (!m) {
        _snprintf(out, cap, "%08lX", (unsigned long)addr);
        out[cap - 1] = 0;
        return;
    }
    DWORD rva = addr - m->base;
    char sym[220];
    DWORD symRva = 0;
    if (NearestExport(m, rva, sym, sizeof(sym), &symRva)) {
        _snprintf(out, cap, "%s+0x%lX (%s+0x%lX)", m->name, (unsigned long)rva,
                  sym, (unsigned long)(rva - symRva));
    } else {
        _snprintf(out, cap, "%s+0x%lX", m->name, (unsigned long)rva);
    }
    out[cap - 1] = 0;
}

const char* ExceptionName(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_BREAKPOINT: return "EXCEPTION_BREAKPOINT";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_PRIV_INSTRUCTION: return "EXCEPTION_PRIV_INSTRUCTION";
    case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
    case EXCEPTION_IN_PAGE_ERROR: return "EXCEPTION_IN_PAGE_ERROR";
    default: return "EXCEPTION";
    }
}

void MakeTimestamp(char* ts, size_t cap)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snprintf(ts, cap, "%04d%02d%02d_%02d%02d%02d_%03d",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    ts[cap - 1] = 0;
}

bool WriteReport(EXCEPTION_POINTERS* ep, const char* reason)
{
    char ts[40];
    MakeTimestamp(ts, sizeof(ts));
    wchar_t baseW[MAX_PATH + 80];
    _snwprintf(baseW, MAX_PATH + 79, L"%ls\\SC2Subtitle_crash_%hs", g_dumpDirW, ts);
    baseW[MAX_PATH + 79] = 0;
    wchar_t txtW[MAX_PATH + 100], dmpW[MAX_PATH + 100];
    _snwprintf(txtW, MAX_PATH + 99, L"%ls.txt", baseW);
    _snwprintf(dmpW, MAX_PATH + 99, L"%ls.dmp", baseW);
    txtW[MAX_PATH + 99] = dmpW[MAX_PATH + 99] = 0;

    char txtA[MAX_PATH + 100], dmpA[MAX_PATH + 100];
    WideCharToMultiByte(CP_ACP, 0, txtW, -1, txtA, sizeof(txtA) - 1, nullptr, nullptr);
    WideCharToMultiByte(CP_ACP, 0, dmpW, -1, dmpA, sizeof(dmpA) - 1, nullptr, nullptr);

    static ModInfo mods[192];
    int nmod = CollectModules(mods, 192);

    FILE* f = fopen(txtA, "w");
    bool txtOk = (f != nullptr);
    if (!f) f = fopen("NUL", "w");        // 文本不可写时丢弃文本，但仍生成 dmp
    if (!f) return false;

    const EXCEPTION_RECORD* er = ep ? ep->ExceptionRecord : nullptr;
    const CONTEXT* c = ep ? ep->ContextRecord : nullptr;
    fprintf(f, "=== SC2Subtitle crash report ===\n");
    fprintf(f, "reason = %s\n", reason ? reason : "(unknown)");
    fprintf(f, "time = %s  pid = %lu  tid = %lu\n", ts,
            (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId());
    fprintf(f, "asi base = %p  log = %ls\n", (void*)GetModuleHandleW(L"SC2Subtitle.asi"), asi::log::PathW());
    if (er) {
        fprintf(f, "\n[exception]\n");
        fprintf(f, "code = %08lX (%s)\n", (unsigned long)er->ExceptionCode, ExceptionName(er->ExceptionCode));
        char sym[300];
        FormatAddr((DWORD)(DWORD_PTR)er->ExceptionAddress, mods, nmod, sym, sizeof(sym));
        fprintf(f, "addr = %p -> %s\n", er->ExceptionAddress, sym);
        if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
            fprintf(f, "access violation: %s at %p\n",
                    er->ExceptionInformation[0] ? "write" : "read",
                    (void*)er->ExceptionInformation[1]);
        if (er->NumberParameters > 2 && er->NumberParameters <= 15) {
            fprintf(f, "params:");
            for (DWORD i = 0; i < er->NumberParameters; ++i)
                fprintf(f, " %08lX", (unsigned long)er->ExceptionInformation[i]);
            fprintf(f, "\n");
        }
    }
    if (c) {
        fprintf(f, "\n[context]\n");
        char s1[300];
        FormatAddr((DWORD)c->Eip, mods, nmod, s1, sizeof(s1));
        fprintf(f, "EIP=%08lX %s\n", (unsigned long)c->Eip, s1);
        fprintf(f, "ESP=%08lX EBP=%08lX EFLAGS=%08lX\n",
                (unsigned long)c->Esp, (unsigned long)c->Ebp, (unsigned long)c->EFlags);
        fprintf(f, "EAX=%08lX EBX=%08lX ECX=%08lX EDX=%08lX ESI=%08lX EDI=%08lX\n",
                (unsigned long)c->Eax, (unsigned long)c->Ebx, (unsigned long)c->Ecx,
                (unsigned long)c->Edx, (unsigned long)c->Esi, (unsigned long)c->Edi);
        fprintf(f, "CS=%04lX DS=%04lX ES=%04lX FS=%04lX GS=%04lX SS=%04lX\n",
                (unsigned long)c->SegCs, (unsigned long)c->SegDs, (unsigned long)c->SegEs,
                (unsigned long)c->SegFs, (unsigned long)c->SegGs, (unsigned long)c->SegSs);

        // 栈扫描：不依赖符号，直接看栈上落入模块的返回地址（带导出符号）
        fprintf(f, "\n[stack scan]\n");
        DWORD sp = c->Esp;
        if (IsReadablePtr((const void*)sp, 16)) {
            int printed = 0;
            for (int i = 0; i < 160 && printed < 72; ++i) {
                DWORD addr = sp + (DWORD)i * 4;
                if (!IsReadablePtr((const void*)addr, 4)) break;
                DWORD v = *(const DWORD*)addr;
                if (!v) continue;
                if (!ModuleOf(v, mods, nmod)) continue;
                char line[340];
                FormatAddr(v, mods, nmod, line, sizeof(line));
                fprintf(f, "  [esp+%03X] %08lX %s\n", i * 4, (unsigned long)v, line);
                ++printed;
            }
        }
    }
    fprintf(f, "\n[modules]\n");
    for (int k = 0; k < nmod; ++k)
        fprintf(f, "  %08lX %08lX %s  %s\n", (unsigned long)mods[k].base,
                (unsigned long)mods[k].size, mods[k].name, mods[k].path);

    // 日志尾部（独立读文件，不碰日志锁，避免在崩溃线程里死锁）
    {
        static char tail[8193];
        size_t n = asi::log::Tail(tail, sizeof(tail), 8192);
        fprintf(f, "\n[log tail %u bytes]\n", (unsigned)n);
        if (n) fwrite(tail, 1, n, f);
        if (n == 0 || tail[n - 1] != '\n') fprintf(f, "\n");
    }

    bool dumpOk = false;
    DWORD dumpErr = 0;
    DWORD dumpFlagsUsed = 0;
    if (g_miniDump) {
        HANDLE h = CreateFileW(dmpW, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD flags = kMdWithDataSegs | kMdWithUnloadedModules | kMdWithThreadInfo |
                          kMdWithIndirectlyReferencedMemory | kMdWithModuleHeaders;
            if (g_fullMemory) flags |= kMdWithFullMemory;
            if (er && er->ExceptionCode == EXCEPTION_STACK_OVERFLOW)
                flags |= kMdIgnoreInaccessibleMemory;
            MD_EXCEPTION_INFO mei;
            PVOID meip = nullptr;
            if (ep && ep->ExceptionRecord && ep->ContextRecord) {
                mei.ThreadId = GetCurrentThreadId();
                mei.ExceptionPointers = ep;
                mei.ClientPointers = FALSE;
                meip = &mei;
            }
            dumpFlagsUsed = flags;
            dumpOk = g_miniDump(GetCurrentProcess(), GetCurrentProcessId(), h, flags, meip, nullptr, nullptr) != FALSE;
            if (!dumpOk) {
                // 某些旧版 dbghelp 对扩展标志返回失败：换新文件，退回最小可靠集合重试
                CloseHandle(h);
                DeleteFileW(dmpW);
                h = CreateFileW(dmpW, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE) {
                    DWORD retryFlags = kMdWithDataSegs | kMdWithThreadInfo;
                    if (g_fullMemory) retryFlags |= kMdWithFullMemory;
                    dumpFlagsUsed = retryFlags;
                    dumpOk = g_miniDump(GetCurrentProcess(), GetCurrentProcessId(), h, retryFlags, meip, nullptr, nullptr) != FALSE;
                }
            }
            if (!dumpOk) dumpErr = GetLastError();
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        } else {
            dumpErr = GetLastError();
        }
    }
    fprintf(f, "\n[minidump]\n");
    if (g_miniDump) {
        if (dumpOk) fprintf(f, "written = %s (flags=0x%X)\n", dmpA, (unsigned)dumpFlagsUsed);
        else fprintf(f, "FAILED err=%lu path=%s\n", (unsigned long)dumpErr, dmpA);
    } else {
        fprintf(f, "dbghelp MiniDumpWriteDump unavailable\n");
    }
    fclose(f);
    return txtOk && (dumpOk || !g_miniDump);
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep)
{
    if (InterlockedCompareExchange(&g_busy, 1, 0) == 0) WriteReport(ep, "UnhandledException");
    LPTOP_LEVEL_EXCEPTION_FILTER app = g_appFilter;
    if (app && app != CrashFilter) return app(ep);
    if (g_prevFilter && g_prevFilter != CrashFilter) return g_prevFilter(ep);
    return EXCEPTION_EXECUTE_HANDLER;
}

static LPTOP_LEVEL_EXCEPTION_FILTER CallRealSetUEF(LPTOP_LEVEL_EXCEPTION_FILTER f)
{
    if (g_setUefOrig) return ((SetUEF_t)g_setUefOrig)(f);
    return SetUnhandledExceptionFilter(f);
}

// 游戏/其它模块再调用 SetUnhandledExceptionFilter(f) 时：记录 f 为 chain，
// 系统里仍保留 CrashFilter；返回值模拟 API 的 previous filter。
static LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUEFDetour(LPTOP_LEVEL_EXCEPTION_FILTER f)
{
    if (f != CrashFilter) g_appFilter = f;
    return CallRealSetUEF(CrashFilter);
}

// hook 不可用时的兜底：定期把 CrashFilter 重新装回系统 filter 位置
static DWORD WINAPI UefWatchThread(LPVOID)
{
    for (;;) {
        Sleep(1000);
        LPTOP_LEVEL_EXCEPTION_FILTER prev = CallRealSetUEF(CrashFilter);
        if (prev && prev != CrashFilter) g_appFilter = prev;
    }
    return 0;
}

void TerminateHandler()
{
    if (InterlockedCompareExchange(&g_busy, 1, 0) == 0) {
        CONTEXT ctx;
        memset(&ctx, 0, sizeof(ctx));
        RtlCaptureContext(&ctx);
        EXCEPTION_RECORD er;
        memset(&er, 0, sizeof(er));
        er.ExceptionCode = 0xE0000001; // 自定义：std::terminate
        er.ExceptionAddress = (void*)ctx.Eip;
        EXCEPTION_POINTERS ep;
        ep.ExceptionRecord = &er;
        ep.ContextRecord = &ctx;
        WriteReport(&ep, "std::terminate");
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

void PureCallHandler()
{
    if (InterlockedCompareExchange(&g_busy, 1, 0) == 0) {
        CONTEXT ctx;
        memset(&ctx, 0, sizeof(ctx));
        RtlCaptureContext(&ctx);
        EXCEPTION_RECORD er;
        memset(&er, 0, sizeof(er));
        er.ExceptionCode = 0xE0000002; // 自定义：_purecall
        er.ExceptionAddress = (void*)ctx.Eip;
        EXCEPTION_POINTERS ep;
        ep.ExceptionRecord = &er;
        ep.ContextRecord = &ctx;
        WriteReport(&ep, "purecall");
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

void InvalidParamHandler(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t)
{
    if (InterlockedCompareExchange(&g_busy, 1, 0) == 0) {
        CONTEXT ctx;
        memset(&ctx, 0, sizeof(ctx));
        RtlCaptureContext(&ctx);
        EXCEPTION_RECORD er;
        memset(&er, 0, sizeof(er));
        er.ExceptionCode = 0xE0000003; // 自定义：invalid_parameter
        er.ExceptionAddress = (void*)ctx.Eip;
        EXCEPTION_POINTERS ep;
        ep.ExceptionRecord = &er;
        ep.ContextRecord = &ctx;
        WriteReport(&ep, "invalid_parameter");
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

void AbortHandler(int)
{
    if (InterlockedCompareExchange(&g_busy, 1, 0) == 0) {
        CONTEXT ctx;
        memset(&ctx, 0, sizeof(ctx));
        RtlCaptureContext(&ctx);
        EXCEPTION_RECORD er;
        memset(&er, 0, sizeof(er));
        er.ExceptionCode = 0xE0000004; // 自定义：abort
        er.ExceptionAddress = (void*)ctx.Eip;
        EXCEPTION_POINTERS ep;
        ep.ExceptionRecord = &er;
        ep.ContextRecord = &ctx;
        WriteReport(&ep, "abort");
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

} // namespace

namespace asi {
namespace crash {

void Install(const wchar_t* dumpDirW, bool fullMemory)
{
    if (InterlockedExchange(&g_installed, 1) != 0) return;
    g_fullMemory = fullMemory;
    g_dumpDirW[0] = 0;
    if (dumpDirW) {
        lstrcpynW(g_dumpDirW, dumpDirW, MAX_PATH);
        CreateDirectoryW(g_dumpDirW, nullptr);
    }
    HMODULE dbg = LoadLibraryW(L"dbghelp.dll");
    if (dbg) g_miniDump = (PFN_MiniDumpWriteDump)GetProcAddress(dbg, "MiniDumpWriteDump");

    // 1) hook SetUnhandledExceptionFilter，防止游戏启动后被覆盖
    HMODULE kbase = GetModuleHandleW(L"kernelbase.dll");
    if (!kbase) kbase = GetModuleHandleW(L"kernel32.dll");
    void* pSetUEF = kbase ? (void*)GetProcAddress(kbase, "SetUnhandledExceptionFilter") : nullptr;
    if (!pSetUEF) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (k32) pSetUEF = (void*)GetProcAddress(k32, "SetUnhandledExceptionFilter");
    }
    bool hooked = false;
    if (pSetUEF) {
        MH_STATUS ms = MH_Initialize();
        if (ms == MH_OK || ms == MH_ERROR_ALREADY_INITIALIZED) {
            ms = MH_CreateHook(pSetUEF, (void*)&SetUEFDetour, &g_setUefOrig);
            if (ms == MH_OK) {
                ms = MH_EnableHook(pSetUEF);
                if (ms == MH_OK) { hooked = true; InterlockedExchange(&g_uefHookOk, 1); }
            }
        }
        if (!hooked) g_setUefOrig = nullptr;
    }
    // 2) 安装初始 filter；若 hook 失败则启动守护线程每秒重装
    LPTOP_LEVEL_EXCEPTION_FILTER prev = CallRealSetUEF(CrashFilter);
    if (prev && prev != CrashFilter) { g_prevFilter = prev; g_appFilter = prev; }
    if (!hooked) {
        HANDLE th = CreateThread(nullptr, 0, UefWatchThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    std::set_terminate(TerminateHandler);
    _set_purecall_handler(PureCallHandler);
    _set_invalid_parameter_handler(InvalidParamHandler);
    signal(SIGABRT, AbortHandler);
    Log("[CRASH] handler ready (minidump=%s, full=%d, uef_hook=%s%s)",
        g_miniDump ? "yes" : "no", fullMemory ? 1 : 0,
        hooked ? "yes" : "no", hooked ? "" : " (watch-thread)");
}

bool WriteManual(const char* reason)
{
    if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) return false;
    CONTEXT ctx;
    memset(&ctx, 0, sizeof(ctx));
    RtlCaptureContext(&ctx);
    EXCEPTION_RECORD er;
    memset(&er, 0, sizeof(er));
    er.ExceptionCode = 0xE0000010;
    er.ExceptionAddress = (void*)ctx.Eip;
    EXCEPTION_POINTERS ep;
    ep.ExceptionRecord = &er;
    ep.ContextRecord = &ctx;
    bool ok = WriteReport(&ep, reason);
    InterlockedExchange(&g_busy, 0);      // 手动转储后仍允许捕获后续崩溃/再次手动转储
    return ok;
}

bool Installed()
{
    return g_installed != 0;
}

} // namespace crash
} // namespace asi
