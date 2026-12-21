// SC2Subtitle.asi - 细胞分裂2（Pandora Tomorrow）简体中文运行时字体/字幕插件
//
// 组合根（composition root）：
//   * core/log      —— 线程安全滚动日志（crash 时附带日志尾部）
//   * core/crash    —— 文本报告 + MiniDump（导出符号 / 栈扫描 / 模块表 / CRT 兜底）
//   * core/module   —— 模块注册表：video / engine-text / subtitle / render
//   * 其余 *.inc    —— 单一编译单元内的游戏逻辑模块（字体图集、引擎文本、字幕、视频、D3D）
//
// 目录结构：
//   <游戏>\system\SC2Subtitle.asi
//   <游戏>\system\SC2Subtitle\SC2Subtitle.yaml
//   <游戏>\system\SC2Subtitle\Subtitle_talk.txt / Subtitle_speech.txt / VideoSubs\*.srt / pages\*
//   <游戏>\system\dump\SC2Subtitle.log / SC2Subtitle.log.prev / SC2Subtitle_crash_*.txt/.dmp
//
// 构建：MinGW 16.2 (i686-w64-mingw32) + MinHook 静态链接
//   script/scpt_font/build_asi.bat
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <atomic>
#define DIRECT3D_VERSION 0x0800
#include <d3d8.h>
#include "MinHook.h"

// 核心服务（独立编译单元：core/log.cpp、core/crash.cpp）
#include "core/log.h"
#include "core/crash.h"
#include "core/module.h"

// 游戏逻辑模块（保持单编译单元，静态符号无需导出）
#include "asi_common.inc"
#include "asi_atlas.inc"
#include "asi_engine.inc"
#include "asi_subtitle.inc"
#include "asi_speech.inc"
#include "asi_video.inc"
#include "asi_canvas.inc"
#include "asi_d3d.inc"

// 模块注册表与安装函数（asi_init.inc 通过参数接收注册表，不依赖全局符号）
static asi::ModuleRegistry g_modules;
#include "asi_init.inc"

// =====================================================================
// 生命周期（组合根）：DllMain 只记句柄并起线程；目录/日志/临界区由
// AsiEnsureBootstrap 在工作线程里一次性完成；配置 → 崩溃处理 → 字体 → 模块线程
// =====================================================================
static LONG g_bootState = 0;      // 0=未开始 1=引导中 2=完成（目录/日志/临界区）

static void AsiEnsureBootstrap()
{
    for (;;) {
        LONG s = InterlockedCompareExchange(&g_bootState, 0, 0);
        if (s == 2) return;
        if (s == 0 && InterlockedCompareExchange(&g_bootState, 1, 0) == 0) {
            InitializeCriticalSection(&g_cmdLock);
            InitializeCriticalSection(&g_gdiLock);
            InitializeCriticalSection(&g_atlasLock);
            DirOfSelf();
            asi::log::Init(g_dumpDirW);
            Log("=== SC2Subtitle.asi v%s loaded (pid=%lu, dir=%s) ===",
                ASI_VERSION, (unsigned long)GetCurrentProcessId(), g_dirA);
            InterlockedExchange(&g_bootState, 2);
            return;
        }
        Sleep(1);                 // 另一个线程正在引导
    }
}

static void AsiInit()
{
    if (InterlockedCompareExchange(&g_inited, 1, 0) != 0) return;
    AsiEnsureBootstrap();
    LoadConfig();
    Log("=== SC2Subtitle.asi v%s attached (pid=%lu, render=%d, hookmask=%d, debug=%d, backend=%s, engine_draw=%d) ===",
        ASI_VERSION, (unsigned long)GetCurrentProcessId(), g_render, g_hookMask, g_debug,
        g_backend == BACKEND_ATLAS ? "atlas" : "gdi", g_engineDraw);
    AtlasInitTable();
    if (g_crashEnabled) asi::crash::Install(g_dumpDirW, g_crashFull != 0);
    InitFont();
    if (g_hookMask == 0 && g_render == 0) { Log("all features disabled"); return; }
    AsiRegisterModules(g_modules);
    HANDLE th = CreateThread(nullptr, 0, AsiInitThread, nullptr, 0, nullptr);
    if (th) CloseHandle(th);
}

static DWORD WINAPI DeferredAsiInit(LPVOID)
{
    Sleep(1000);
    AsiInit();
    return 0;
}

extern "C" __declspec(dllexport) void InitializeASI()
{
    AsiInit();
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        // loader lock 下只做最少的事：记录模块句柄并起引导线程。
        // 目录解析、日志文件 I/O、临界区初始化、配置与 hook 安装全部在工作线程完成。
        g_hInst = hinst;
        g_self = hinst;
        HANDLE th = CreateThread(nullptr, 0, DeferredAsiInit, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    // DLL_PROCESS_DETACH：不做清理。本 ASI 的生命周期 = 进程生命周期；
    // 退出时引导/模块安装/UEF 守护线程可能仍在运行，在 loader lock 下等待会死锁，
    // 删除临界区或 Release D3D 纹理也不安全。日志每行 WriteFile 已落盘，资源由进程回收。
    return TRUE;
}
