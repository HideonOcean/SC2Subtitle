# SC2Subtitle.asi 插件内部说明

> 运行时插件源码在 `src/`：UE2 游戏《细胞分裂：明日潘多拉》的中文字形注入、双框字幕、
> 过场视频 SRT、日志与崩溃转储。当前快照即仓库版本 **V0.1.0**（源码内部版本号 `v1.2.8`，
> 日志横幅打印 `SC2Subtitle.asi v1.2.8 loaded`）。

## 1. 功能一览

| 模块 | 说明 |
| --- | --- |
| 中文字形 | 运行期改写 `UFont` 的 remap 哈希表与 `Characters`；字形来自离线预渲染的 2048×512 DXT3 页（左上保留原版英文页，CJK 从 x=512 起），由引擎自己采样绘制 |
| 排版 | `engine_draw=1` 时换行、裁剪、滚动、字宽全部交还引擎（宽度读引擎自己的 `USize`） |
| 字色 | 与引擎一致（`COLOROP=MODULATE2X`），`text_gain` 可提亮 |
| 字幕文本 | `SC2Subtitle\Subtitle_talk.txt`：`[SubTitle]` 段 `十进制 id=文本`（id = `scene<<16 \| SndResourceM mid`，3905 条非空）；供主框 TALK 与 bark 框 |
| speech 字幕 | `SC2Subtitle\Subtitle_speech.txt` 只存 `Class / SoundShort / Section / Key / Package`；`AEPattern::Talk` 用类名+声音短名查目录，再用 `Core.dll Localize()` 取样关卡 `.int` |
| 字幕闸门 | `SPEECH`（`AEPattern::Speech` 或目录命中的 Talk，主框）/ `TALK`（未命中目录的 Talk，主框）/ `BARK`（`EPawn::_Talk` 独立调用，bark 框）；`SND+0x15DD0` 事件样本（type==1）消费最近闸门 |
| 字幕通道 | 主框（SPEECH + 非 bark TALK）、bark 框（仅 bark，`bark_wrap` 装饰）、过场视频 SRT；各自字号/底色/linger/挂起仲裁，两框独立互不打断 |
| 时长/队列 | 事件样本的采样点数 ÷ 采样率 + `linger`；仲裁「同文本忽略 + 最短可见 + 单槽挂起 + 挂起 TTL」 |
| 过场视频 | 钩 `binkw32` Open/CopyToBuffer/CopyToBufferRect/Close，按帧号取 `VideoSubs\<视频名>.srt`（UTF-8/UTF-16）；视频期间屏蔽游戏内字幕 |
| 日志 | `core/log`：线程安全、每条即写、时间/线程/级别、4MB 滚动到 `.log.prev`；启动保留上一轮 |
| 崩溃处理 | `core/crash`：文本报告（导出符号、寄存器、栈扫描、模块表、日志尾部）+ MiniDump + CRT 兜底；接管 `SetUnhandledExceptionFilter` |
| 生命周期 | `DllMain` 只记录句柄并起引导线程；目录/日志/临界区/配置/hook 都在工作线程完成；`DLL_PROCESS_DETACH` 不做清理 |

## 2. 源码结构

```
src/
├─ asi.cpp                 组合根：include 核心服务与模块，ModuleRegistry，生命周期
├─ asi_init.inc            4 个安装模块：video / engine-text / subtitle / render
├─ asi_common.inc          版本、全局、字符串/配置
├─ asi_atlas.inc           图集 backend / GDI 兜底 / 绘制队列
├─ asi_engine.inc          Engine 文本钩子、UFont 注入、DXT3 页
├─ asi_subtitle.inc        字幕通道、SND/Talk/Speech 钩子、Subtitle_talk.txt
├─ asi_speech.inc          speech 目录 + Core Localize + SPEECH/TALK/BARK 闸门
├─ asi_video.inc           过场视频（binkw32 + SRT）
├─ asi_canvas.inc          引擎画布字幕（实验）
├─ asi_d3d.inc             D3D8 绘制 / 内联绘制 / SetRes / Unlock
└─ core/
   ├─ log.h / log.cpp      滚动日志；Tail() 给崩溃报告附带
   ├─ crash.h / crash.cpp  文本报告 + MiniDump + CRT 兜底 + UEF 接管
   └─ module.h             模块注册表（顺序 init / 逆序 shutdown / 统一日志）
```

编译单元：`asi.cpp`（含全部 `*.inc`）+ `core/log.cpp` + `core/crash.cpp`；外部只依赖 MinHook 源文件
与系统库（gdi32、user32）。

## 3. 关键实现要点

1. **字体修补**（`TryInjectFont`）：保留原 256 个 ASCII 字符的 `Characters`，把 CJK 追加到末尾
   （`CPP=4096`），重建 remap 哈希；`UTexture::Init(2048,512)` 填 DXT3 页；不装 SetTexture/GetTexture。
   字体用 `UObject::GetName` 识别，避免 `ETitleFont` / `ETitleBoldFont` 字形页混用（HUD 计时器
   数字错字的根因）。
2. **GMalloc 所有权**：`chars/ents/buckets` 用游戏自己的 FMalloc 分配（每次调用重新读取
   `?GMalloc@@3PAVFMalloc@@A`，因为启动早期它指向占位空桩，随后才被 exe 替换）。详见分析文档 §5。
3. **字幕键**：官方 `SubTitleBegin(id, dur)` 用 `sprintf("%d", id)` 查 `HUD [SubTitle]`；
   `id = scene<<16 | SndResourceM mid`。`SND+0x15DD0` 节点 `+0x00` 就是 id，`+0x09`(dword) 为
   PCM 字节数，`+0x0A/+0x0B` 采样点数/采样率。
4. **Talk → Speech 桥接**：`HookTalk` 调用 `SpeechResolve` 查 `(UObject 类名, 声音短名)` 目录；
   命中 → SPEECH 闸门，文本由 `Core.dll ?Localize@@YAPB_WPB_W000H@Z` 取关卡 `.int`；未命中 →
   TALK 闸门。
5. **双框**：`g_chMain`（`[size]` 等）/ `g_chBark`（`[bark_*]`；旧 `[talk_*]` 别名兼容）；
   `ChPush/ChPump` 状态机。
6. **ABI**：本构建 `FString` 为 16 字节 `{Data, Num, Max, Extra}`；`AEPattern::Speech` 原函数
   thiscall `ret 0x28`，hook 参数结构必须是 16 字节（`static_assert` 保护）。
7. **日志与崩溃**：`[+ms][HH:MM:SS.mmm][T=tid][I/W/E] msg`；`core/crash` 先写 `.txt` 再调
   `MiniDumpWriteDump`（失败退回最小标志重试）；`txt` 打不开时改开 `NUL` 仍写 dmp；
   `SetUnhandledExceptionFilter` 被游戏再次调用时记录到 chain，始终保持 `CrashFilter`。
8. **D3D8 兼容**：`g_skipUntil` 在 SetRes 前后停画 1.5s；`DeviceUsable()` 校验设备 vtable；
   `HookSetRes` 跳过同参数的健康设备重复调用（v1.2.8）；`HookUnlock` 里 `DrawQueue` 自绘
   字幕/视频通道，`HookBlitText`（Engine+0x1458A0）处理非注入字体的 CJK 串。
9. **已废弃**：`Subtitles.txt`、`leaf_sizes.txt`、`mid_map.txt`、`chatter.txt`、`scene_align.txt`
   等中间表不再被运行期读取（`scene_bank_mid.py`/`export_leaf_sizes.py` 等仅留作历史分析）。

## 4. 配置（`config/SC2Subtitle.yaml`）

运行时读取 `<游戏>\system\SC2Subtitle\SC2Subtitle.yaml`。常用键：

| 键 | 含义 |
| --- | --- |
| `[font]` | 默认字体文件（GDI 兜底/缺字） |
| `[size]` / `[background_transparency]` / `[linger]` | 主框字号/底色/停留 |
| `[speech]` / `[speech_native]` / `[speech_catalog]` / `[talk]` | 主框内容开关 |
| `[bark_channel]` / `[bark_size]` / `[bark_transparency]` / `[bark_linger]` / `[bark_wrap]` | bark 框 |
| `[video]` / `[video_size]` / `[video_transparency]` | 过场视频字幕 |
| `[font_px]` / `[text_gain]` / `[glyph_inset]` / `[sub_y_pct]` / `[sub_width_pct]` / `[sub_max_lines]` | 字体度量与排版 |
| `[debug]` | 位掩码：`1`=日志 `4`=崩溃转储；默认 5 |
| `[crash_full]` | `true` = MiniDump 追加完整内存 |

引擎参数固化在源码里（yaml 不提供）：`engine_draw=1`、`inject_page=1`、`hookmask=111`、
`unlock_draw=1`、`offset=0`、`ui_space=auto`、宽屏自动等比。

## 5. 构建与测试

环境：32 位 MinGW-w64（GCC C++17，`-O2`），MinHook 源文件；静态链接 libgcc/libstdc++。
产物 `SC2Subtitle.asi` 导出 `InitializeASI`，导入表仅 KERNEL32/USER32/GDI32。

```bat
tools\build_asi.bat        rem 仓库根；MINHOOK_DIR 默认 ..\MinHook，MINGW_BIN 可设
```

工作区原始脚本对应 `script/scpt_font/build_asi.bat`。冒烟测试见 [work-chain.md](work-chain.md) §6，
运行期日志检查见 §7。

## 6. 历史版本（内部迭代，重置前）

> V0.1.0 = 下列开发里程碑的最终状态（v1.2.8）。重置前的 v1.0.0–v1.2.8 git 历史与 tag 已移除
> （备份仅在工作区 `backup/`，不入库）。

- `v1.2.8` 规避启动期 `d3d8.dll+0x2409B/2409D` 崩溃：`HookSetRes` 跳过「同参数 + 设备健康」的
  冗余 SetRes；`P2 renderDev` / `[VID] open` 日志加 `caller=模块+0xRVA`。
- `v1.2.7` 生命周期加固：`DllMain` 只记句柄并起线程；`AsiEnsureBootstrap` 一次性初始化目录/临界区/日志；
  detach 不清理；`log::Shutdown` 不删临界区、`g_ready` 原子；`crash::WriteReport` 的 NUL 兜底、
  `WriteManual` 复位 `g_busy`；subtitle/render 模块用 `HookOne` 准确返回失败；清理未用旧变量/探针。
- `v1.2.6` 修复 `GameMalloc` 取到占位 GMalloc 导致字体注入全部失败（文字错位）：每次分配重新读取
  `?GMalloc@@3PAVFMalloc@@A`。
- `v1.2.5` 修复退出期 `SplinterCell2.exe+0x2DEA`：字体缓冲区改用 Core GMalloc 分配。
- `v1.2.4` 数据文件规范名：`speech_catalog.txt` → `Subtitle_speech.txt`，
  `subtitle.txt` → `Subtitle_talk.txt`。
- `v1.2.3` 崩溃转储接管：MinHook 拦截 `SetUnhandledExceptionFilter`，记录游戏 filter 为 chain，
  保持 `CrashFilter`；hook 失败时守护线程每秒重装。
- `v1.2.2` 修复 `HookSpeech` 的 `FString` 参数结构少 4 字节（16 字节 FString / `ret 0x28`）。
- `v1.2.1` 按 SCSC 分法重组为双框：主框 = SPEECH + 非 bark TALK；bark 框 = `EPawn::_Talk` 独立调用；
  `Subtitle_speech.txt` 补齐 CHT-only 对白（689 条候选键）；yaml 恢复 `[bark_*]` 并兼容 `[talk_*]`。
- `v1.2.0` 字幕架构重做：闸门区分 SPEECH/TALK；speech 文本改由 `Subtitle_speech.txt` + Core `Localize`
  取样关卡 `.int`（废除 `Subtitles.txt`）；`asi.cpp` 改为组合根，新增 `core/log`、`core/crash`。
- `v1.1.34` speech 字幕初版（`Subtitles.txt` 声音名→文本桥接）；Talk/Speech 统一闸门。
- `v1.1.19` 闲聊恢复播放队列；探针版新增 TEXTCALL。
- `v1.1.18` 删除上一套对齐方案，字幕回到“收到即显示、时长=音频长度”。
- `v1.1.17` 图集/GDI 贴图按设备缓存；文字裁剪框外扩 1px。
- `v1.1.16` 探针/诊断与发布版分离；去重精确匹配；GDI 兜底 2048 宽度上限。
- `v1.1.15`–`v1.1.12` 灌图集探针（mip/UTexture 落盘、FFontPage/UTexture dump）。
- `v1.1.11` 内联绘制补 GDI 兜底；chatter 时长改用正确文件名。
- `v1.1.10` 修 v1.1.9 副作用（视口缓存、同帧重复不再跳过、队列非空不续期）。
- `v1.1.9` 文字改为引擎画字的当口就地绘制（inline_draw=1）；闲聊到点不立刻消失。
- `v1.1.8` 关卡闲聊改为播放队列（每句播满自身时长）。
- `v1.1.7` 同帧重复绘制去重（忽略颜色）。
- `v1.1.6` 字幕一次画完，末行贴 `sub_y_pct` 向上长。
- `v1.1.5` 长台词按时间分页；`sub: first draw` 诊断。
- `v1.1.4` 角色包绑定按证据打分；`QueueText` 增加 `OVERLAP` 取证日志。
- `v1.1.3` 钩 `UD3DRenderDevice::SetRes`，重置前释放自建纹理并停画 1.5s；崩溃报告扫栈输出模块+偏移。
- `v1.1.2` 关卡 NPC 闲聊字幕；改分辨率崩溃（`TestCooperativeLevel` 判活）。
- `v1.1.1` 设备失效后 `g_lastDev` 野指针修复；`text_gain` / `glyph_inset`；`BLIT OVERFLOW` 诊断。
- `v1.1.0` 字体替换 + 逐句字幕（SndResourceM 换算 + `[SubTitle]`）；文本收敛为 `Subtitle_talk.txt`。
- `v1.0.0` 历史版本（废弃）。

## 7. 已知环境问题

- 原版 `uplay_r2.dll` 的 D3D8 钩子在插件改写设备状态后会写空指针崩溃（`uplay_r2+0x7A7C`）；
  用 Goldberg r2 extended 的 `upc_r2_loader.dll` 替换后不再崩溃（代价：Ubisoft 服务/成就/校验可能受影响）。
- 引擎只认 `English/French/German/Italian/Spanish` 五个语言目录，中文只能以 `.int` 覆盖英文原文。
- 本地 exe `.text` 被 Steam 压缩/绑定（`.bind`），静态反汇编是乱码；运行时指令需从 MiniDump 读取。
