# SC2Subtitle

**SC2（《Tom Clancy's Splinter Cell: Pandora Tomorrow》，UE2）本地化分析
（以简体中文为示例）—— 分析、工作链路、工具与运行时字幕/字体插件 `SC2Subtitle.asi`。**

[English](README.md) · 中文说明 · **V0.1.0**

---

## 这是什么

本仓库是一份「UE2 时代游戏如何做简体中文本地化」的实例分析，以《细胞分裂：明日潘多拉》
（Splinter Cell: Pandora Tomorrow，Steam 英文执行程序版）为样本，包含：

- **分析**（[docs/localization-analysis.md](docs/localization-analysis.md)）：游戏怎样存文本、
  官方繁体中文版（CHT）与英文版（EN）差在哪、字幕/声音事件 ID/字库如何工作、哪些层需要在
  运行时替换；
- **工作链路**（[docs/work-chain.md](docs/work-chain.md)）：官方繁体 → 简体文本重建、
  字幕表与 speech 目录提取、音频重提取与 Whisper 转写、字体页生成、部署/打包/冒烟；
- **工具与运行期插件**：ASI 插件源码（`src/`）、流水线脚本（`tools/`）、配置参考
  （`config/SC2Subtitle.yaml`）、宽屏补丁简中兼容改动说明（`patches/wsf/`）；
- **来自其他开源项目的帮助**（[docs/credits.md](docs/credits.md)）。

**游戏数据不入库**：官方/衍生的 `.int` 文本、`.u` 包、音频、字体、字体图集/页、生成的
字幕表与编译出的 `.asi` 都留在本地工作区（由脚本从你自己的合法游戏文件生成）。

## 为什么可行 —— 以及它对做别的汉化的人有什么用

分析得出的关键事实：

1. **文本用覆盖层，不重编 `.u` 包**。引擎只认五个语言目录（`English/French/German/Italian/Spanish`），
   但 ASI Loader 的 FileLoader 能按 `system/global.ini` 的
   `[FileLoader] OverloadFromFolder=update` 把 `system/update/Localization/English/*.int`
   覆盖到原文件之上；译文层就是纯 UTF-16LE `.int`。
2. **官方繁体中文（CHT）是译文来源**。官方数字版简体有删改，不采用；项目用 OpenCC `t2s` +
   人工词表把官方繁体转简。规模：官英 2681 键 + 2 个 WSF 兼容键；2636 键有官繁译文，
   45 键保留英文；共 22 个 `.int`。
3. **Talk vs Speech**。EN 与 CHT 的 `EchelonPattern.u` 脚本不同：CHT 把很多
   `AEPattern::Talk(Sound)` 改成了 `Speech(Localize(section, key, package), Sound)`。
   EN 的 674 个 Talk `(类名, 声音名)` 组里 673 组有 CHT Speech 对应（`Subtitle_speech.txt`，
   689 条候选键）；其余 NPC 对白文本在关卡 `.int` 里，运行时用 `Core.dll Localize()` 取样。
4. **字幕**。官方 CHT `HUD.int [SubTitle]` 表 4937 条（1032 条空值，加载 3905 条），
   事件 id = `scene << 16 | SndResourceM mid`；`SNDDSound3DDLL+0x15DD0` 的 tracking 节点
   带同样的 id 与采样点数/采样率。插件画 SCSC 式两个框：主框 = SPEECH + 非 bark TALK；
   bark 框 = 仅 bark（`EPawn::_Talk` 在 Speech/Talk 调用链外）；另有 Bink 过场 SRT。
5. **字体**。4 套引擎 `UFont` 没有 CJK 字形。插件把每个 `UTexture` 扩成 2048×512 DXT3 页
   （左上保留原版英文页，CJK 从 x=512 起），重建 `Characters` 与 remap 哈希表，并用游戏
   自己的 `GMalloc` 分配这些缓冲区（引擎退出/GC 时才能安全 `Free`）。
6. **音频与转写**。官方 CHT Speech 音频按关卡/段/键重新提取（`<Package>.<Key>.wav`，
   冲突时加段名消歧），用 Whisper（Faster-Whisper-XXL，`distil-large-v3.5`）转写成
   `GEN` 文本基底。

## 工作链路

```
官方英文 .int ─┐
官方繁体 .int ─┴─ prepare_text / cht2chs ─> CHS .int + CSV ── deploy text ──┐
官方繁体 HUD [SubTitle] ──────────────────> Subtitle_talk.txt ─────────────┤
EN Talk + CHT Speech (EchelonPattern.u) ──> Subtitle_speech.txt ───────────┤
CHT Speech 音频 ─> Whisper ───────────────> GEN .int (audio_text) ─────────┤
TTF ─> gen_atlas / gen_inject_pages ──────> atlas_*.bgra, *.dxt3 + *.tsv ──┤
                                                                            ▼
                                          游戏 system\  +  SC2Subtitle.asi
```

完整命令与数据格式见 [docs/work-chain.md](docs/work-chain.md)。

## 仓库结构

| 路径 | 内容 |
| --- | --- |
| `README.md` / `README.zh-CN.md` | 项目说明（英文 / 中文） |
| `CHANGELOG.md` | 版本说明（当前 **V0.1.0**） |
| `docs/localization-analysis.md` | 文本系统、Talk vs Speech、字幕、字体、音频、WSF、崩溃分析笔记 |
| `docs/work-chain.md` | 端到端工作链路、命令、测试与日志检查 |
| `docs/plugin-internals.md` | ASI 架构、关键实现要点、配置、历史版本 |
| `docs/credits.md` | 其他开源项目的帮助 |
| `src/` | ASI 插件源码：组合根、核心服务（`core/`）、游戏模块（`asi_*.inc`） |
| `tools/` | 流水线脚本（文本/字幕/speech/字体/部署/冒烟）与 `build_asi.bat` |
| `config/SC2Subtitle.yaml` | 运行期配置参考 |
| `patches/wsf/README.md` | 宽屏补丁兼容改动说明（两个 CJK 感知的 HUD matcher） |

不在仓库：官方或翻译后的游戏文本、`.u` 包、音频、字体、字体页/图集、生成的字幕表、
编译出的 `.asi`。

## 构建

依赖：32 位 MinGW-w64（GCC，C++17）和 [MinHook](https://github.com/TsudaKageyu/minhook) 源码。

```bat
set MINHOOK_DIR=<MinHook 源码目录>
set MINGW_BIN=<MinGW bin 目录>       rem 可选，默认用 PATH 里的 gcc/g++
tools\build_asi.bat
```

`tools/build_asi.bat` 分别编译 `src/core/log.cpp`、`src/core/crash.cpp` 与 `src/asi.cpp`
（内含全部游戏模块），链接 MinHook 目标与静态 libgcc/libstdc++。产物 `SC2Subtitle.asi`：
Win32 DLL，导出 `InitializeASI`，导入表仅 `KERNEL32.dll`、`USER32.dll`、`GDI32.dll`。
细节见 [docs/plugin-internals.md](docs/plugin-internals.md) §5。

## 测试

无需启动游戏即可跑冒烟/回归：

```bash
set SC2_ROOT=<工作区根>                         rem 含 out/、localization/、package/ 的目录
python -I tools/scpt_asi/smoke_check.py          # 产物/数据不变量/最新日志断言
python -I tools/scpt_asi/smoke_check.py --skip-log
```

`smoke_check.py` 是只读回归脚本，期望工作区里已经生成 `out/CHS`、游戏 `update` 覆盖层文本
等（详见脚本内断言）；从本仓库目录运行时需要 `SC2_ROOT`。

两个 C++ 冒烟（`tools/scpt_asi/smoke/smoke_core.cpp`、`smoke_crash.cpp`）覆盖模块注册表、
日志轮转/重新 Init、崩溃处理（UEF 接管、late override 链、手动转储/MiniDump）。
编译命令见 [docs/work-chain.md](docs/work-chain.md) §6。

## 来自其他项目的帮助

见 [docs/credits.md](docs/credits.md)。主要有：

- [WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack) —— 宽屏钩子、
  `SetRes`/视频处理及 SC1 的“跳过冗余 SetRes”先例。基线：`scpt` release 2026-09-25 的资产
  （SHA-256 `fe75d8ed…5efdff8`，commit `2c176e1`）。
- [Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) —— ASI 加载与
  FileLoader `update` 覆盖层。
- [MinHook](https://github.com/TsudaKageyu/minhook) —— 全部运行时 hook。
- [Xidi](https://github.com/samuelgr/Xidi)、[DSOAL](https://github.com/kcat/dsoal)、
  [Goldberg r2 extended](https://github.com/Detanup01/Goldberg_r2_extended) —— 手柄、音频、
  可选的 Uplay overlay 替换。
- [OpenCC](https://github.com/BYVoid/OpenCC) —— 繁化简。
- [Subtitle Edit](https://github.com/SubtitleEdit/subtitleedit) +
  [Faster-Whisper-XXL](https://github.com/Purfview/whisper-standalone-win) —— GEN 的音频转写。
- [Ghidra](https://github.com/NationalSecurityAgency/ghidra)、
  [UELib](https://github.com/EliotVU/Unreal-Library)、
  [UE Explorer](https://github.com/UE-Explorer/UE-Explorer)、
  [Ubitunedec](https://github.com/ldeon/Ubitunedec) —— 逆向分析与包解析。
- 文泉驿点阵宋体（WenQuanYi Bitmap Song）—— 默认字幕字体（不随仓库分发）。
- [SC1Subtitle](https://github.com/HideonOcean/SC1Subtitle) —— 同作者 SC1 项目：双框字幕模型、
  仲裁状态机与诊断约定参考。

## 版本

`MAJOR.MINOR.PATCH`，当前 **V0.1.0**（2026-12-22）。2026-12-22 重置了仓库历史：
旧 v1.0.0–v1.2.x 历史与 tag 已移除；**V0.1.0** 即当前模块化 ASI 源码快照（内部迭代版本 v1.2.8）。
每个版本在 [CHANGELOG.md](CHANGELOG.md) 有同名小节；tag 为带注释 tag，注释即 Patch Notes；
**不在 GitHub 发布 Release**。

> 非官方、非商业的同人项目，与 Ubisoft 及发行方无关。
> 逆向内容仅用于学习与互操作性研究。仓库不包含任何游戏资源，需要自备合法游戏副本。
