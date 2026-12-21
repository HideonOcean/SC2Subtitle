// ---- core/crash.h：崩溃转储（文本报告 + MiniDump） ----
//
// 方案（参考 Breakpad/Crashpad 的进程内兜底与 WER LocalDumps 约定）：
//   * SetUnhandledExceptionFilter 捕获未处理异常，写 <dump>\SC2Subtitle_crash_<ts>.txt/.dmp
//   * 另外挂 CRT terminate / purecall / invalid_parameter / SIGABRT，写同格式报告
//   * 文本报告：异常码/地址、模块+导出符号、寄存器、栈扫描（带符号）、模块表、日志尾部
//   * MiniDump：DataSegs + ThreadInfo + UnloadedModules + IndirectlyReferencedMemory + ModuleHeaders，
//     可选 FullMemory（[crash_full]=true）；栈溢出时自动追加可读内存标记
#pragma once

#include <windows.h>

namespace asi {
namespace crash {

// 安装崩溃处理器；dumpDirW 为 dump 目录（日志文件由 log 模块自行管理）
void Install(const wchar_t* dumpDirW, bool fullMemory);

// 主动生成一次转储（terminate / 非法参数等非 SEH 路径）；会写文件并返回是否成功
bool WriteManual(const char* reason);

bool Installed();

} // namespace crash
} // namespace asi
