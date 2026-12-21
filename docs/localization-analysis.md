# SC2（《细胞分裂：明日潘多拉》）简中本地化分析

> 本文记录把《Tom Clancy's Splinter Cell: Pandora Tomorrow》（SCPT，常简称 SC2）Steam 版
> 做成简体中文时可复用的结论：游戏怎么存文本、官方繁体中文版（CHT）和英文版（EN）差在哪、
> 字幕与字库怎么工作、哪些层可以运行时替换、以及踩过的崩溃点。具体操作步骤见
> [work-chain.md](work-chain.md)，插件实现见 [plugin-internals.md](plugin-internals.md)。

## 1. 游戏与文本系统

- 引擎：Unreal Engine 2（build 102，licensee 28），包签名 `0x9E2A83C1`。
  EN 版为 2025 年 VS2022 重编译的 Steam 版；CHT 版是 2004 年 VS2003 构建（`EchelonPattern.u`
  等脚本与 EN 不同，见 §3）。
- 文本在 `Localization/English/*.int`（以及各 `.u` 包内的 `Localization` 数据）；格式为
  UTF-16LE（带/不带 BOM 都有）、`[Section]` + `Key=Value`、`\n` 为字面量。
- 引擎只认五个语言目录：`English / French / German / Italian / Spanish`。中文没有独立语言目录，
  因此走 **英文目录的文件覆盖层**：
  - ASI Loader 的 FileLoader 读取 `system/global.ini` 的
    `[FileLoader] OverloadFromFolder=update`；
  - 把简体 `.int` 放在 `system/update/Localization/English/*.int` 即可覆盖 `system/Localization/English`
    里的同名文件；
  - 不需要重编 `.u` 包，可完全撤除。
- 载入图同样可用 `update/LoadingScreens/English/*.tga` 覆盖。
- **WSF 覆盖注意**：宽屏补丁（WidescreenFixesPack, WSF）安装包自带 4 个英文
  `update/Localization/English/*.int`（`HUD`、`P_0_0_1_Handcuff`、`P_1_1_1_EMBASSY`、`P_3_1_1_MARKET`）。
  若在简中之后安装/覆盖 WSF，这 4 个文件会退回英文（菜单/HUD 变英文）；装完 WSF 后重新部署
  简中 `.int` 即可（保留它的 `update/GUI.u`）。

## 2. 文本链路：官方繁体 → 简体

- 官方发行过简体版本，但有删改，不采用；**译文来源固定为官方繁体 CHT**。
- 转换：OpenCC `t2s`（仅字形，默认不换词）→ 人工词表覆盖（可选）→ 去 CJK 排版空格 →
  UTF-16LE+BOM / CRLF。基架（键集合与顺序）以官方英文 `ENG/*.int` 为准。
- 当前规模：官英 2681 键 + 2 个 WSF 兼容键（`HUD.CHECKPOINT`、`HUD.CHECKPOINTNAME`，仅 WSF 有，
  保持英文值）；其中 2636 键有官方繁体译文，45 键无译文保留英文。
- 编辑面是 CSV：`[Section].Key,English,中文`（UTF-8 BOM）；`csv_to_txt.py` 回写 `.int`，
  `prepare_text.py` 可从官方 EN/CHT 重建全套 CHS 与 CSV。
- 官方英文里就存在重复键（`HUD.NAME` 两次、`P_1_1_1_TrainingText.Training_0108L` 两次），
  不是补丁引入的。

## 3. Talk vs Speech：英文版“缺失”的 NPC 对白

官方 EN 与 CHT 的 `EchelonPattern.u` 脚本不同：

- EN 大量使用 `AEPattern::Talk(Sound'...', CharacterIndex, ...)`：只播音，没有文本参数；
- CHT 把其中很多改成
  `Speech(Localize("Section","Key","Package"), Sound'...', ...)`：播音并显示文本
  （官方左上角通讯框 `ECommunicationBox`）。
- 统计 `EchelonPattern` 源：EN `Talk` 695 / `Speech` 592；CHT `Talk` 7 / `Speech` 1280。
  以 `P432_sadonomovement` 为例：EN 的 6 句是 `Talk(Play_43_080_01..06)`，CHT 对应
  `Speech(Localize("P432_sadonomovement","Speech_0002L..0007L","...P_4_3_2_TV"), ...)`。
- 结论：这不是文本/字库/字幕表缺失，而是 EN 脚本没有 `Speech` 调用；EN 的关卡 `.int` 里
  往往**有这些键和文本**，只是没被引用（“有文本无调用”）。

插件据此做桥接：

- 扫描 EN `AEPattern::Talk` 与 CHT `Speech(Localize(...))` 的对应关系，生成
  `Subtitle_speech.txt`（只存 `Class / SoundShort / Section / Key / Package`，不含译文）。
- 统计：EN Talk 674 个 `(类名, 声音名)` 组，673 组找到 CHT Speech 对应；目录共 689 行
  （14 组多候选；仅 `P221_SothBehavior/Play_00_00_00` 无对应，走普通 TALK）。
- 11 个 `Speech_*` 键是 CHT 新增、ENG 缺行，已补进 CHS（从 CHT 繁转简）；4 个
  `P412_SadonoClone Speech_0001L..4L` 在 ENG/CHT 均无行，对应音频是约 2 秒静音，无法转写。
- 运行期：`AEPattern::Talk` 先用 `(UObject 类名, 声音短名)` 查目录，命中则调
  `Core.dll ?Localize@@YAPB_WPB_W000H@Z` 直接取样关卡 `.int`（覆盖层当前语言），
  文本随关卡 `.int` 更新，不在插件里固化。

## 4. 字幕系统

### 4.1 官方 CHT 的 [SubTitle] 表

- `HUD.int` 的 `[SubTitle]` 段共 4937 条键值，其中 1032 条空值；插件加载 3905 条非空。
- 键 `id = scene << 16 | SndResourceM mid`；官方 CHT `AEPattern::Talk / Speech` 设置
  `iShowSubTitle(+0x580)`，`AEPlayerController::SubTitleBegin` 消费后按事件 id 本地化
  `HUD [SubTitle]`。
- 运行期事件来自 `SNDDSound3DDLL+0x15DD0`（官方 CHT `vEnterTrackingSample` 的同构入口）：
  样本节点 `+0x00` 就是事件 id，`+0x01` 为 event type（`==1` 表示 tracking 语音），
  `+0x0A / +0x0B` 为采样点数/采样率（用于计算时长）。
- 数据结构：`Subtitle_talk.txt` 为单文件 `[SubTitle]` 段 `十进制 key=文本`（空值行保留以便
  与官方表逐行对照）。旧的 `leaf_sizes.txt` / `mid_map.txt` / `chatter.txt` 等换算表已废弃，
  运行期直接按事件 id 查表。

### 4.2 插件的双框分法（对齐 SCSC / SC1Subtitle）

- **主框**：`SPEECH` + 非 bark 的 `TALK`
  - `SPEECH` 来自 `AEPattern::Speech` 或目录命中的 `AEPattern::Talk`（文本 = 关卡 `.int`）；
  - 普通 `TALK` = `AEPattern::Talk` 未命中目录，按事件 id 查 `[SubTitle]`。
- **bark 框**：仅独立 bark —— `EPawn::_Talk` 在 `AEPattern::Speech/Talk` 调用链之外
  （`g_specialCallDepth == 0`），文本查 `[SubTitle]` 并加 `bark_wrap`（默认 `*`）装饰。
- **视频框**：钩 `binkw32` 的 `BinkOpen / BinkCopyToBuffer / BinkCopyToBufferRect / BinkClose`，
  按 `VideoSubs/<视频名>.srt` 与帧号/帧率取句；视频期间屏蔽游戏内字幕。
- 两个字幕框独立仲裁（同文本忽略、最短可见、单槽挂起、挂起 TTL），互不打断。
- 闸门：主槽 `SPEECH/TALK` + bark 槽 `BARK`，`HookSpeech` / `HookTalk` / `HookPawnTalk` 分别置位；
  SND 样本（type==1）消费最近槽；原调用内未同步消费时 `SpeechPushDirect` 兜底直接上屏。

### 4.3 已知的官方 EN/CHT 差异与文本变体

- 同一 `(类名, 声音名)` 在 CHT 里可能对应多个关卡文本键（14 组多候选），目录按顺序取第一个
  非空结果。
- 官方 CHT 的 `[SubTitle]` 里 `LD*` 是音效描述行；插件保留全部条目，不再按 wav 名过滤。

## 5. 字体系统

- 引擎字体是 4 套 `UFont`：`ETextFont`（正文）、`EHUDFont`（HUD）、`ETitleFont`、
  `ETitleBoldFont`（标题/计时器）。每套 `UFont` 内有：
  - `CPP`（每页字符数，偏移 `+0x2C`）、`FontPages` 指针（`+0x30`）、页数（`+0x34`）；
  - remap 哈希表（entries 指针 `+0x3C`、buckets 指针 `+0x48`、桶数 `+0x4C`、表计数 `+0x50`）；
  - 每页 16 字节：`Texture(+0)`、`Characters` 数据指针 `(+4)`、`Num(+8)`、`Max(+12)`；
    每个 `Characters` 项 16 字节：`StartU`、`StartV`、`USize`（前进宽度）、`VSize`（行高）。
- 原版字体没有 CJK 字形，只有 256 个拉丁/符号字符。
- 方案（`inject_page=1`，v1.2.1 起）：
  - 离线用 WenQuanYi Bitmap Song 生成 **2048×512 DXT3** 页（`<Font>.dxt3 + .tsv`）：
    左上 512×256 保留原版英文页，CJK 从 x=512 起；拉丁字形仍用原版字符表；
  - 运行期 `UTexture::Init(tex, 2048, 512)` 扩容，填 1MB DXT3 mip；不装 SetTexture/GetTexture
    钩子（`inject_override=0`），由引擎 D3DDrv 自己采样；
  - 保留原 `Characters`，追加 CJK 到末尾，`CPP=4096`，重建 remap 哈希表；
  - 字体识别用 `UObject::GetName`（`ETitleFont` 与 `ETitleBoldFont` 的 `'A'` 度量几乎一样，
    只靠 VSize 会把两套字形页混用，导致 HUD 计时器数字错字）；
  - `engine_draw=1` 时不接管绘制：改完 UFont 后由引擎自己排版/绘制，排版、裁剪、逐像素滚动
    均复用引擎实现。
- 图集（字幕自绘用）：`atlas_<px>.bgra + metrics_<px>.txt`，8 套字号 12/14/16/18/24/28/32/36，
  2048×2048；默认字体 WenQuanYi Bitmap Song 16px（GPLv2 + 字体嵌入例外，**不随仓库分发**）。
- **内存所有权**：写入 `UFont/FFontPage` 的 `chars / ents / buckets` 缓冲区必须用游戏自己的
  `Core.dll ?GMalloc@@3PAVFMalloc@@A`（vtable slot 0 `Malloc(size, tag)`）分配；退出/GC 时引擎用
  同一自定义 FMalloc `Free`。用 CRT `new` 分配的指针会被它的区域表判为非法 → 退出崩溃。
  另外 `?GMalloc@@3PAVFMalloc@@A` 是**指针变量**：启动早期指向 Core.dll 占位 FMalloc
  （空桩，Malloc 返回 0），随后 `SplinterCell2.exe` 才替换为自己的 FMalloc（运行时对象
  `0x1068B420`）；必须每次分配重新读取该变量（v1.2.5 只缓存一次导致注入全部失败、文字错位）。

## 6. 音频、GEN 与 Whisper

- 官方 CHT Speech 对白音频从 `data/Sounds` 提取（`export_speech.py`）：
  - 命名：`<Package>.<Key>.wav`（`(Package,Key)` 唯一时，351 个）；冲突时
    `<Package>.<Section>.<Key>.wav`（930 个，293 组冲突）；另有一个示例别名硬链接
    `P_4_3_2_TV.Speech_0002L.wav`；
  - 共 1281 个 speech 音频；另按 talk `[SubTitle]` ID 导出 3904 个 `<ID>.wav`
    （3905 个非空 ID，缺 1 个），`temp/voices` 合计 5186 个 `.wav`。
- Whisper 转写（`build_gen.py`）：使用 Subtitle Edit 自带的
  `Purfview-Faster-Whisper-XXL/faster-whisper-xxl.exe` + `distil-large-v3.5` 模型：
  `--batch_recursive --model distil-large-v3.5 --language en --output_format text --device cuda`；
  1281 个音频得 1273 条非空转写。
- **GEN（General）文本目录**（`localization/txt/GEN/`，22 个 `.int`，UTF-16LE+BOM）：
  - 主 GEN：官方 EN 为底（键序/英文值）+ 2 个 WSF 兼容键 + 11 个 CHT-only `Speech_*`
    （官方繁转简）+ 4 个 P412 空键占位（共 2698 行）；NPC 对白键由 Whisper 英文转写回填；
  - `GEN/audio_text/*.int`：同结构，1281 个 CHT Speech 键全部写入 Whisper 文本；
  - `GEN/speech_audio_text.tsv`：按 `(Package,Section,Key)` 索引音频/官方文本/转写。

## 7. WSF（宽屏补丁）兼容

- 上游：[ThirteenAG/WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack)
  的 `scpt` release；本项目基线是 release 资产
  `SplinterCellPandoraTomorrow.WidescreenFix.zip`（SHA-256 `fe75d8ed…5efdff8`，13,533,632 B，
  2026-09-25），对应源码 commit `2c176e1`（2026-09-25，`scpt: revert #2199`）。
- 文本差异（WSF 四个英文 `.int` vs 官方英文）：236 条（added 2 / changed 234）；
  新增键 `HUD.CHECKPOINT`、`HUD.CHECKPOINTNAME` 官方中/英都没有，仅作英文兼容键并入基础 CHS。
- 简中 HUD 兼容改动（对 WSF 源码，2 个 matcher，见 [../patches/wsf/README.md](../patches/wsf/README.md)）：
  - `IsWeaponNameText`：原条件按英文 `ETextFont`（VSize=14）写死为 `X>=491, Y=423..438`；
    简中 CJK VSize=16，中文装备名落在 `Y≈422..439` 且最长名居中后 X 可到约 489 →
    放宽为 `X 470..610, Y1 420..426, Y2 435..442`；
  - `IsTopDialogueMenuText`：原条件 `Y1>=43`；超过 3 行的通信框文字用 `PixelScrollText`
    滚动首行会在 `Y=43-iPartialPixels`（约 30..42）→ 放宽下界到 `Y1>=27`。
- 版本追踪（2026-12-22 核对）：`scpt` release 资产自 2026-09-25 起未变（digest 与本地基线
  一致）；release 说明没有 GC / `AEAIController` / `LoadMap` / `SetRes` 相关修复；
  master 后续提交是 Fusion Fix 重构（2026-11-02 改名 `SplinterCellPandoraTomorrow.FusionFix`，
  之后为 Xidi/输入/菜单/INI 等提交），未发现针对下述崩溃的修复。
- WSF 自带 UAL（Ultimate ASI Loader）会加载根目录的 `SC2Subtitle.asi`；本项目的 `global.ini`
  负责 update 覆盖层。共存时先装 WSF，再装本插件；若用本包的 `dinput8.dll` 会覆盖 WSF 的
  Xidi（`dinput8.dll`），一般跳过它保留 Xidi。
- 钩子重叠：双方都钩 `D3DRenderDevice::SetRes`（MinHook / safetyhook 叠加）；
  WSF 还钩 `UTexture::Tick` / `FCanvasUtil::DrawTile` 调用点等，本项目不钩这些。

## 8. 崩溃与诊断笔记

这些是开发期间实际遇到、可与同类 UE2 项目互相参考的点：

1. **退出期 `SplinterCell2.exe+0x2DEA`（UFont 缓冲区所有权）**
   - 崩溃在 exe 自定义 `FMalloc::Free`（`exe+0x2DB0`）：`esi = ((ptr>>16 & 0xFF)<<5) +
     table[ptr>>24]`，表项为 0（MinGW 堆不在游戏堆区域）→ 读 `[esi+0x10]` 越界。
   - 原因：字体注入把 CRT `new` 的 `chars/ents/buckets` 指针写进 UFont/FFontPage，退出
     `PurgeGarbage` 销毁 UFont 时按 GMalloc 释放。
   - 修复：用 `Core.dll ?GMalloc@@3PAVFMalloc@@A` 指向的 FMalloc 的 `Malloc(size, tag)` 分配
     （见 §5）。
2. **启动期 `d3d8.dll+0x2409B / 2409D`（重复 SetRes 的设备重置 UAF）**
   - 现象（v1.2.5/v1.2.7 首次启动复现 3 次）：`[VID] open Intro.bik` 后 7ms 再次出现
     同分辨率的 `SetRes 2560x1440`；随后在 `D3DDrv Unlock` 开头（`D3DDrv+0x90E8760`）遍历
     `[renderDev+0x4698+0x30/+34]` 两个 D3D8 接口时崩溃；dmp 里这些对象的内存已回到
     GMalloc 空闲链表（`[ptr]=下一空闲, [ptr+4]=1`）→ double Release。
   - 规避（v1.2.8）：`HookSetRes` 对「与上次成功参数相同 + 设备存在 +
     `TestCooperativeLevel()==D3D_OK`」的重复调用直接返回 1，不触发设备重置（对齐同作者
     SC1 WSF 的做法）；设备丢失/参数不同仍走原路径。日志加 `caller=模块+0xRVA`。
3. **关卡加载 GC：`Echelon.dll AEAIController::Destroy` 悬空指针（12-17 / 12-18）**
   - `C0000005`，EIP=`0x00000A60`，异常参数 `[0x8, 0xA60]`（DEP 执行违例）；
     栈 `PurgeGarbage ← CollectGarbage ← UGameEngine::LoadMap ← Browse ← Tick ←（WSF 桩）`。
   - `Destroy` 遍历 `[controller+0x7a8]→[+0x36c]` 链表并 `call [vtable+0xc]`；头节点的
     `[0]=空闲链表下一块, [+4]=1`，内存已被其它数据覆盖 → 游戏侧悬空指针/重复释放。
     活动栈无 `SC2Subtitle.asi` 帧。
   - 关闭 WSF 后未能复现；另外 12-17 还记录过切换关卡时
     `Echelon.dll+0x30DA0 (AEPattern::execSpeech+0x250)` 崩溃（`Characters[]` 在关卡切换时
     未初始化/已释放），当时怀疑与 WSF `EnableCheckpoints=1` 改变关卡切换时序有关，也需
     WSF 开/关对照。
4. **`AEPattern::Speech` FString ABI（v1.2.2）**
   - 本构建的 `FString` 是 16 字节 `{Data, Num, Max, Extra}`，原函数 thiscall `ret 0x28`。
     hook 参数结构少 4 字节会让原函数参数错位并让调用方每次少弹 4 字节栈 → 运行 14 分钟后
     `AActor::ProcessState` 崩溃。修正后 `static_assert(sizeof(FStringArg)==16)`。
5. **崩溃转储接管（v1.2.3）**
   - 游戏启动后会再调用 `SetUnhandledExceptionFilter` 覆盖插件 UEF；插件用 MinHook 拦截该 API，
     把游戏 filter 记入 chain 并始终保留自己的 `CrashFilter`（先写自建 txt+MiniDump，再调游戏
     filter）；hook 失败时守护线程每秒重装。不用 VEH 写盘，避免首机会异常误转储。
6. **Uplay overlay**：原版 `uplay_r2.dll` 的 D3D8 钩子在插件改动设备状态后会写空指针
   （`uplay_r2+0x7A7C`）；用 Goldberg r2 extended 的 `upc_r2_loader.dll` 替换可绕过
   （代价：Ubisoft 服务/成就/校验可能受影响）。
7. **其它**：`Engine.dll` 里 `UTexture::Init` 扩容后不调用 `FlushResource`（cache id 不对应），
   靠 `LastUpdateTime + bRealtimeChanged` 刷新；`g_lastDev` 在被销毁后要经
   `DeviceUsable()` 校验再使用，否则会 `call [0+0xCC]`。
8. **调试经验**：本地 exe `.text` 被 Steam 压缩/绑定（`.bind`），磁盘反汇编是乱码；
   真指令要从自建 MiniDump 里取。D3D8 的崩溃常见于设备重置/丢失后仍用旧接口指针。

## 9. 已知限制

- 引擎只认 5 个语言目录，文本靠覆盖层而非新增语言；载入图同理。
- 官方 CHT 的 `[SubTitle]` 中 1032 条空值没有文本（miss 属预期）；4 个 P412 speech 无文本/静音。
- 官方 CHT 与 EN 的脚本差异只覆盖能做 `(类名, 声音名)` 对应的部分；仅 1 组无对应走 TALK。
- WSF release 自 2026-09-25 起未更新；master 已改名为 Fusion Fix，与本项目验证过的基线不同。
- 官方 EN/CHT 构建 ABI（函数 RVA、结构偏移）是版本相关的；本仓库的常量只保证对当前 Steam
  版与 2004 CHT 版成立，换版本需要重新核对。
