# 更新说明

> 版本号规则：`MAJOR.MINOR.PATCH`；**是否发版、发什么号由项目所有者决定**。
> 每个版本的 tag 注释即该版本的 Patch Notes；**不在 GitHub 发布 Release**。
> 2026-12-22 重置仓库历史：当前源码定为 **V0.1.0**（对应内部迭代版本 v1.2.8）；
> 旧 v1.0.0–v1.2.x 历史与 tag 已移除（旧历史备份仅保留在工作区 `backup/`，不入库）。

## V0.1.0 — 2026-12-22

首个公开版本。仓库从“仅插件源码”重建为 **“SC2（以简中为示例）本地化分析 + 工作链路 / 工具 +
其他 GitHub 项目的帮助”** 项目；运行期插件以当前模块化源码快照（内部 v1.2.8）发布。

### 项目结构与文档

- 新增双语 README（`README.md` / `README.zh-CN.md`）、`CHANGELOG.md`。
- 新增 `docs/`：
  - `localization-analysis.md`：游戏文本系统、官方繁体→简体链路、Talk vs Speech、
    字幕系统（`[SubTitle]` / SND 事件 / 双框）、字体注入、音频与 Whisper GEN、WSF 兼容、
    崩溃诊断笔记；
  - `work-chain.md`：从官方 EN/CHT 资源到部署/打包/冒烟的完整命令链路；
  - `plugin-internals.md`：ASI 架构、模块、关键实现、配置与历史版本；
  - `credits.md`：来自其他开源项目的帮助。
- 新增 `tools/`：工作区 `script/` 的快照（`sc2_build/`、`scpt_font/`、`scpt_asi/` 含冒烟测试、
  `ue2dump/`、`ghidra/`）及仓库相对的 `build_asi.bat`；脚本支持 `SC2_ROOT` 环境变量覆盖工作区根。
- 新增 `config/SC2Subtitle.yaml`（运行期配置参考）、`patches/wsf/README.md`（WSF 简中 HUD 兼容改动说明）。
- `.gitignore` 排除构建产物、游戏数据/衍生文本/音频/字体/图集，以及运行期目录。

### 运行期插件源码（`src/`，内部版本 v1.2.8）

- 组合根 `asi.cpp` + `core/log` + `core/crash` + `core/module.h` + 游戏模块 `asi_*.inc`。
- 4 个安装模块：`video` / `engine-text` / `subtitle` / `render`（`asi_init.inc`，
  `AsiRegisterModules(ModuleRegistry&)` 按引用传参；`HookOne` 统一 hook 状态返回）。
- 字体：4 套 `UFont` 的 DXT3 页注入（2048×512）与 remap/Characters 改写；`UTexture::Init` 扩容；
  `UObject::GetName` 字体识别；缓冲区经游戏 `GMalloc` 分配（`?GMalloc@@3PAVFMalloc@@A`
  为指针变量，每次分配重新读取）。
- 字幕：SCSC 式双框（主框 = SPEECH + 非 bark TALK；bark 框 = `EPawn::_Talk` 独立 bark）+
  过场视频 SRT；`AEPattern::Speech` 的 16 字节 `FString` 参数 ABI（`ret 0x28`）；
  目录命中后 `Core.dll Localize()` 取样关卡 `.int`。
- 生命周期（v1.2.7）：`DllMain` 只记句柄并起线程，`AsiEnsureBootstrap` 一次性初始化目录/临界区/日志；
  `DLL_PROCESS_DETACH` 不做清理；`log` 原子 `g_ready`、`Shutdown` 不删临界区；
  `crash::WriteReport` 文本不可写时仍写 dmp、`WriteManual` 复位 `g_busy`。
- D3D8（v1.2.8）：`HookSetRes` 跳过同参数且 `TestCooperativeLevel()==D3D_OK` 的冗余 SetRes
  （规避启动期第二次 SetRes 重置设备后 `Unlock` 释放已失效 D3D8 接口的 UAF）；
  `P2 renderDev` / `[VID] open` 日志加 `caller=模块+0xRVA`。
- 崩溃转储（v1.2.3）：MinHook 拦截 `SetUnhandledExceptionFilter`，保持 `CrashFilter` 在系统位置并
  记录游戏 filter 到 chain（hook 失败时守护线程重装）；不使用 VEH 写盘。

### 已知问题 / 限制

- 关闭 WSF 后，`Echelon.dll AEAIController::Destroy` 的 LoadMap/GC 悬空指针崩溃未能复现；
  根因未定（游戏侧悬空释放，活动栈无 ASI 帧）。
- 启动期 `d3d8.dll+0x2409B/2409D` 崩溃（重复同分辨率 SetRes）的规避路径需要实机验证；
  关闭 WSF 的会话中 SetRes 参数不同，未触发跳过分支。
- 官方游戏数据（文本/音频/字体页/补丁包）不随仓库分发；脚本需要本地合法游戏文件。
