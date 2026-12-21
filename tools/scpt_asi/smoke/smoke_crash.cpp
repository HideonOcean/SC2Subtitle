// 冒烟测试：core/crash.cpp（UEF 接管 / late override / 手动转储 / 文本报告字段）
#include "core/log.h"
#include "core/crash.h"
#include <windows.h>
#include <cstring>
#include <cstdio>
#include <exception>

static const wchar_t* kDir = L"D:\\Code_GL\\SCPT\\temp\\smoke_test\\crash_out";

static LONG WINAPI AppFilter(EXCEPTION_POINTERS*) {
    wchar_t p[MAX_PATH];
    _snwprintf(p, MAX_PATH, L"%ls\\app_filter_called.txt", kDir);
    FILE* f = _wfopen(p, L"w");
    if (f) { fputs("app filter called", f); fclose(f); }
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(int argc, char** argv) {
    CreateDirectoryW(kDir, nullptr);
    asi::log::Init(kDir);
    Log("crash_test start mode=%s", argc > 1 ? argv[1] : "plain");
    asi::crash::Install(kDir, false);
    if (argc > 1 && std::strcmp(argv[1], "late") == 0) {
        LPTOP_LEVEL_EXCEPTION_FILTER prev = SetUnhandledExceptionFilter(AppFilter);
        Log("late SetUnhandledExceptionFilter(AppFilter) returned %p", (void*)prev);
        Log("about to crash after late override");
        volatile int* p = nullptr;
        *p = 1;
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "manual") == 0) {
        bool ok = asi::crash::WriteManual("manual-test");
        Log("manual result=%d", ok ? 1 : 0);
        return ok ? 0 : 2;
    }
    if (argc > 1 && std::strcmp(argv[1], "manual2") == 0) {
        bool ok1 = asi::crash::WriteManual("manual-test-1");
        bool ok2 = asi::crash::WriteManual("manual-test-2");
        Log("manual2 result=%d,%d", ok1 ? 1 : 0, ok2 ? 1 : 0);
        return (ok1 && ok2) ? 0 : 2;
    }
    if (argc > 1 && std::strcmp(argv[1], "terminate") == 0) {
        Log("about to throw std::terminate");
        std::terminate();
    }
    Log("about to crash");
    volatile int* p = nullptr;
    *p = 1;
    return 0;
}
