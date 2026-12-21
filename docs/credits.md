# 来自其他 GitHub / 开源项目的帮助（Credits）

本项目站在许多开源工作之上。下面按“帮到了什么”列出；所有第三方项目版权归各自作者所有，
本仓库不包含它们的二进制或源码副本（除非另有说明）。

| 项目 | 许可证 | 在 SC2Subtitle 里帮到了什么 |
| --- | --- | --- |
| [ThirteenAG/WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack)（`scpt`） | MIT | 宽屏补丁（WSF）基线：release `SplinterCellPandoraTomorrow.WidescreenFix.zip`（2026-09-25，SHA-256 `fe75d8ed…5efdff8`，对应源码 `2c176e1`）。提供 widescreen HUD/FMV/D3DDrv/Engine 钩子参考、`DisplayVideo` 与 `SetRes` 处理思路（本项目 v1.2.8 的冗余 SetRes 跳过参考了同仓库 SC1 的 `D3DRenderDeviceSetRes` 做法）、以及 `EnableCheckpoints` 等开关。本项目只额外改了两个 HUD 文本 matcher 以兼容 CJK 字形（见 [../patches/wsf/README.md](../patches/wsf/README.md)）。 |
| [ThirteenAG/Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) | MIT | ASI 加载器（`dinput8.dll`、`msacm32.dll`/`msvfw32.dll` 形态）与 FileLoader 的 `global.ini` `OverloadFromFolder=update` 覆盖层机制；`InitializeASI()` 入口约定。 |
| [TsudaKageyu/minhook](https://github.com/TsudaKageyu/minhook) | BSD-2-Clause | 全部运行时 hook（AEPattern::Speech/Talk、EPawn::_Talk、SND+0x15DD0、UCanvas 文本函数、blit、SetRes/Unlock、binkw32、SetUnhandledExceptionFilter）。源文件直接参与编译。 |
| [samuelgr/Xidi](https://github.com/samuelgr/Xidi) | BSD-3-Clause | 手柄支持（`dinput8.dll` 代理）；WSF 包的 Xidi 配置与 profile 切换机制；本项目共存时保留 Xidi 的 `dinput8.dll`。 |
| [kcat/dsoal](https://github.com/kcat/dsoal) | LGPL-2.1 | DirectSound 替换，恢复 EAX 音频支持；随 WSF 发布包使用。 |
| [Detanup01/Goldberg_r2_extended](https://github.com/Detanup01/Goldberg_r2_extended) | — | Uplay R2 模拟器（`upc_r2_loader.dll`），绕过原版 `uplay_r2.dll` 在改写 D3D8 设备状态后的崩溃；仅作为可选组件，不随仓库分发。 |
| [BYVoid/OpenCC](https://github.com/BYVoid/OpenCC) | Apache-2.0 | 官方繁体 → 简体（`t2s`）转换，是 `cht2chs.py` 的核心依赖。 |
| [SubtitleEdit/subtitleedit](https://github.com/SubtitleEdit/subtitleedit) | MIT | 字幕编辑工具；其自带的 Faster-Whisper-XXL 用于 GEN 的音频转写（见下）。 |
| [Purfview/whisper-standalone-win](https://github.com/Purfview/whisper-standalone-win) | — | Faster-Whisper-XXL 命令行（`faster-whisper-xxl.exe` + `distil-large-v3.5` 模型）批量转写 speech 音频。 |
| [NationalSecurityAgency/ghidra](https://github.com/NationalSecurityAgency/ghidra) | Apache-2.0 | 反编译 `SNDDSound3DDLL.dll`、`Engine.dll`、`Echelon.dll` 等，得到文本/字体/字幕/SND 的偏移与调用关系；`tools/ghidra/` 是当时用的 headless 脚本。 |
| [EliotVU/Unreal-Library](https://github.com/EliotVU/Unreal-Library)（UELib） | MIT | 解析 UE2 `.u` 包、列出导出与反编译 UnrealScript；`tools/ue2dump/Ue2Dump.cs` 基于它导出 `.u` 文本（UELib 对 SCPT 定制包的部分属性解析不完整，仅用其可用部分）。 |
| [UE-Explorer/UE-Explorer](https://github.com/UE-Explorer/UE-Explorer) | GPL-3.0 | 浏览/查看 `.u` 包结构（`tool/UEExplorer`）。 |
| [ldeon/Ubitunedec](https://github.com/ldeon/Ubitunedec) | — | 早期调查 Ubisoft 音频容器时参考了其解码思路/工具；最终 SCPT 的 Speech/talk 音频由 `export_speech.py` / `export_voices.py` 直接按包/键从游戏 `data/Sounds` 提取（Ubitunedec 本身不支持 SCPT 的容器）。 |
| [WenQuanYi Project](https://sourceforge.net/projects/wqy/) | GPLv2 + 字体嵌入例外 | 默认字幕/兜底字体 **WenQuanYi Bitmap Song**（16px/13px 等）；字体文件不随仓库分发，需从发行版获取。 |
| [HideonOcean/SC1Subtitle](https://github.com/HideonOcean/SC1Subtitle) | — | 同作者的 SC1 项目：字幕信道状态机（`ChPush/ChPump`）、SCSC 式双框分法（主框 SPEECH + 非 bark TALK / bark 框）、`DrawSubTitle` 思路与日志/崩溃模块的参考；本项目“以 SC2 为示例”的仓库结构也沿用其约定。 |

## 关于 WSF 源码与发布

- 本项目只在本地工作区编译过 WSF 兼容版（基线 release 源码 + 两个 HUD matcher 改动），
  不向上游提交、不随本仓库分发 WSF 二进制。
- 2026-12-22 核对：`scpt` release 资产自 2026-09-25 起未更新；上游 master 已于 2026-11-02
  改名为 Fusion Fix 并调整布局，后续提交未包含针对本项目所遇 LoadMap GC 崩溃的修复。

## 免责

非官方、非商业的同人项目，与 Ubisoft 及发行方无关。仓库只包含本项目自己的源码、脚本与
分析文档；不包含游戏本体、游戏资源（官方/衍生文本、音频、`.u`、字体图集、载入图等）或
第三方字体。逆向内容仅用于学习与互操作性研究。
