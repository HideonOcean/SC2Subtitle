// ---- core/module.h：轻量模块注册表（初始化/关闭顺序、统一日志） ----
//
// 参考 WSF 的“dllmain 只做组合根 + 各模块 import/Init”结构；这里用固定的静态表，
// 不需要堆分配，适合 ASI 这种小体积、进程内插件。
#pragma once

#include "log.h"
#include <cstring>

namespace asi {

struct Module {
    const char* name;
    bool (*init)(void* ctx);
    void (*shutdown)(void* ctx);
};

class ModuleRegistry {
public:
    static const int kMaxModules = 24;

    void Add(const char* name, bool (*init)(void* ctx), void (*shutdown)(void* ctx) = nullptr)
    {
        if (n_ >= kMaxModules) {
            Log("[MOD] registry full; skip %s", name ? name : "(null)");
            return;
        }
        mods_[n_].name = name;
        mods_[n_].init = init;
        mods_[n_].shutdown = shutdown;
        state_[n_] = false;
        ++n_;
    }

    void InitAll(void* ctx)
    {
        for (int i = 0; i < n_; ++i) {
            if (!mods_[i].init) { state_[i] = true; continue; }
            Log("[MOD] init %s", mods_[i].name);
            bool ok = mods_[i].init(ctx);
            state_[i] = ok;
            Log("[MOD] %s %s", mods_[i].name, ok ? "OK" : "FAILED");
        }
        Log("[MOD] init complete (%d modules)", n_);
    }

    void ShutdownAll(void* ctx)
    {
        for (int i = n_ - 1; i >= 0; --i) {
            if (!state_[i]) continue;
            if (mods_[i].shutdown) {
                Log("[MOD] shutdown %s", mods_[i].name);
                mods_[i].shutdown(ctx);
            }
            state_[i] = false;      // 没有 shutdown 回调的模块也要清状态
        }
    }

    int Count() const { return n_; }
    const Module* At(int i) const { return (i >= 0 && i < n_) ? &mods_[i] : nullptr; }
    bool Active(const char* name) const
    {
        for (int i = 0; i < n_; ++i)
            if (state_[i] && mods_[i].name && strcmp(mods_[i].name, name) == 0) return true;
        return false;
    }

private:
    Module mods_[kMaxModules] = {};
    bool state_[kMaxModules] = {};
    int n_ = 0;
};

} // namespace asi
