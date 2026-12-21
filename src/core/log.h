// ---- core/log.h：线程安全的滚动文本日志（ASI 核心服务） ----
//
// 设计参考 spdlog basic_file_sink 的最小可用子集（无堆分配格式化、每条即写）：
//   * 启动时把上一次日志改名为 SC2Subtitle.log.prev（保留上一轮现场）
//   * 当前日志超过上限自动轮转到 .prev
//   * 每行带 运行毫秒 / 本地时间 / 线程号 / 级别；WriteFile 无缓冲，崩溃时已落盘
//   * 崩溃报告通过 Tail() 附带日志尾部，便于把崩溃和最后行为对上
#pragma once

#include <windows.h>
#include <cstdarg>
#include <cstddef>

namespace asi {
namespace log {

enum Level { kDebug = 0, kInfo = 1, kWarn = 2, kError = 3 };

// 初始化日志（dirW 为 dump 目录，fileName 默认 SC2Subtitle.log）
void Init(const wchar_t* dirW, const char* fileName = "SC2Subtitle.log");
void Shutdown();
bool Ready();
const wchar_t* PathW();

void Write(Level lv, const char* fmt, ...);
void VWrite(Level lv, const char* fmt, va_list ap);

// 读取当前日志最后 want 字节到 out（NUL 结尾）；返回实际字节数
size_t Tail(char* out, size_t cap, size_t want);

} // namespace log
} // namespace asi

// 现有模块沿用的全局日志入口（等价于 Info）
void Log(const char* fmt, ...);
