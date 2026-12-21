// 冒烟测试：core/module.h 模块注册表 + core/log.cpp 日志（不加载游戏）
#include "core/log.h"
#include "core/module.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <string>

static std::string g_seq;
static bool InitA(void*) { g_seq += "A"; return true; }
static bool InitB(void*) { g_seq += "B"; return false; }
static bool InitC(void*) { g_seq += "C"; return true; }
static bool InitD(void*) { g_seq += "D"; return true; }
static void ShutA(void*) { g_seq += "a"; }
static void ShutB(void*) { g_seq += "b"; }
static void ShutC(void*) { g_seq += "c"; }
static bool InitN(void*) { return true; }

static int g_fail = 0;
static void Check(bool ok, const char* what)
{
    if (ok) printf("ok   %s\n", what);
    else { printf("FAIL %s\n", what); ++g_fail; }
}

static std::string ReadAll(const wchar_t* path, size_t maxBytes)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) return std::string();
    std::string s;
    char buf[4096];
    while (s.size() < maxBytes) {
        size_t n = fread(buf, 1, sizeof(buf), f);
        if (!n) break;
        s.append(buf, n);
    }
    fclose(f);
    return s;
}

int main()
{
    wchar_t dir[MAX_PATH];
    GetModuleFileNameW(nullptr, dir, MAX_PATH);
    wchar_t* sl = wcsrchr(dir, L'\\');
    if (sl) *sl = 0;
    wcscat(dir, L"\\out");
    CreateDirectoryW(dir, nullptr);

    asi::log::Init(dir);
    Check(asi::log::Ready(), "log Ready after Init");
    Log("smoke start marker=42");

    // ---- ModuleRegistry ----
    {
        asi::ModuleRegistry reg;
        Check(reg.Count() == 0, "registry starts empty");
        reg.Add("A", InitA, ShutA);
        reg.Add("B", InitB, ShutB);
        reg.Add("C", InitC, ShutC);
        reg.Add("D", InitD, nullptr);
        Check(reg.Count() == 4, "registry count=4");
        reg.InitAll(nullptr);
        Check(g_seq == "ABCD", "InitAll order A B C D");
        Check(reg.Active("A") && !reg.Active("B") && reg.Active("C") && reg.Active("D"),
              "Active reflects init result (B failed)");
        Check(reg.At(1) && strcmp(reg.At(1)->name, "B") == 0, "At(1) == B");
        Check(reg.At(-1) == nullptr && reg.At(99) == nullptr, "At out-of-range -> null");
        reg.ShutdownAll(nullptr);
        Check(g_seq == "ABCDca", "ShutdownAll reverse, skips failed/no-shutdown (C then A)");
        Check(!reg.Active("A") && !reg.Active("C") && !reg.Active("D"), "Active false after shutdown");
        for (int i = 0; i < 30; ++i) {
            char nm[16];
            snprintf(nm, sizeof(nm), "m%d", i);
            static char names[30][16];
            strcpy(names[i], nm);
            reg.Add(names[i], InitN, nullptr);
        }
        Check(reg.Count() == asi::ModuleRegistry::kMaxModules, "registry caps at kMaxModules (24)");
    }

    // ---- log: Tail / rotation ----
    char tail[4096];
    size_t n = asi::log::Tail(tail, sizeof(tail), 2048);
    Check(n > 0 && strstr(tail, "smoke start marker=42") != nullptr, "Tail returns recent log");

    std::string pad(900, 'x');
    for (int i = 0; i < 5000; ++i)
        Log("pad %04d %s", i, pad.c_str());
    Log("smoke end marker=99");

    wchar_t cur[MAX_PATH], prev[MAX_PATH + 8];
    _snwprintf(cur, MAX_PATH, L"%ls\\SC2Subtitle.log", dir);
    _snwprintf(prev, MAX_PATH + 8, L"%ls.prev", cur);
    std::string prevData = ReadAll(prev, 1 << 20);
    std::string curHead = ReadAll(cur, 4096);
    std::string curData = ReadAll(cur, 1 << 20);
    Check(!prevData.empty(), "log rotated: .prev exists");
    Check(prevData.find("smoke start marker=42") != std::string::npos, ".prev holds pre-rotation log");
    Check(curHead.find("=== SC2Subtitle log (rotated from .prev) ===") != std::string::npos,
          "rotated log has banner");
    n = asi::log::Tail(tail, sizeof(tail), 2048);
    Check(n > 0 && strstr(tail, "smoke end marker=99") != nullptr, "Tail after rotation has end marker");
    Check(curData.find("[+") == 0 || curData.find("\n[+") != std::string::npos, "log has elapsed-prefixed lines");

    asi::log::Shutdown();
    Check(!asi::log::Ready(), "log Ready false after Shutdown");

    // Shutdown 后再次 Init 应可用（不再删除临界区）
    Log("after shutdown should be dropped");
    asi::log::Init(dir);
    Check(asi::log::Ready(), "log Ready after re-Init");
    Log("smoke reinit marker=77");
    n = asi::log::Tail(tail, sizeof(tail), 2048);
    Check(n > 0 && strstr(tail, "smoke reinit marker=77") != nullptr, "re-Init log writes");
    Check(strstr(tail, "should be dropped") == nullptr, "log write after Shutdown dropped");
    asi::log::Shutdown();

    printf(g_fail ? "SMOKE_FAIL (%d)\n" : "SMOKE_PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
