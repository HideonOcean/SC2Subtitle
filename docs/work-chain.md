# 工作链路（Work chain）

> 从官方 EN / CHT 资源到可部署的简中补丁的完整流程。分析依据见
> [localization-analysis.md](localization-analysis.md)，插件实现见
> [plugin-internals.md](plugin-internals.md)。
>
> 文中路径以工作区根为基准（例如 `script/sc2_build/...`、`localization/...`、
> `tool/SCPTFontASI/...`）。本仓库的 `tools/` 是 `script/` 的快照；在仓库里运行时设置
> `SC2_ROOT=<工作区根>`（见 [../tools/README.md](../tools/README.md)）。

## 0. 环境与目录

| 依赖 | 用途 |
| --- | --- |
| Windows + 原版游戏（Steam） | 文本/音频/字体页/运行验证的本地来源；本项目不随仓库分发任何游戏数据 |
| Python 3（`-I` 运行） | 全部流水线脚本 |
| `opencc`（[OpenCC](https://github.com/BYVoid/OpenCC)） | 官方繁体 → 简体 |
| `Pillow` | 字体页/图集生成 |
| 32 位 MinGW-w64 GCC（C++17） + [MinHook](https://github.com/TsudaKageyu/minhook) | 编译 `SC2Subtitle.asi` |
| [Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)（`dinput8.dll` 等） | 加载 ASI 与 FileLoader 覆盖层 |
| Subtitle Edit 自带 Faster-Whisper-XXL（可选） | GEN 的音频转写 |
| Ghidra / UELib / UE Explorer（可选） | 逆向分析与包解析 |

工作区约定（仅分析用、不入库的目录）：

```
package/          官方原始包与参考（只读）
backup/           必要备份（原始 zip、旧版本等）
localization/     文本、字体、载入图、CSV
  txt/ENG|CHT|CHS|GEN/*.int
  csv/CHS/*.csv, csv/wsf/*.csv
script/           构建脚本（本仓库 tools/ 的源）
tool/SCPTFontASI/ 插件仓库（本仓库）；运行期数据放在其 SC2Subtitle/、data/、pages/ 等
temp/             中间产物（wav、Whisper 输出、对象文件等）
out/CHS/          唯一发布包
out/optional/     可选组件（WSF 兼容版、Goldberg）
```

## 1. 文本：官方繁体 → 简体 .int 与 CSV

```
官方 EN txt/ENG/*.int ─┐
                       ├─ prepare_text.py ──> txt/CHS/*.int（ENG 键序）
官方 CHT txt/CHT/*.int ┘        │            └──> csv/CHS/*.csv（编辑面）
                                │  OpenCC t2s + 人工词表；无译文保留英文
                                ▼
                         csv_to_txt.py（人工编辑 CSV 后回写 .int）
                                ▼
                         deploy.py text → system/update/Localization/English/*.int
```

```bash
python -I script/sc2_build/prepare_text.py      # 从官方 EN/CHT 重建 CHS 与 CSV
python -I script/sc2_build/csv_to_txt.py        # CSV → .int
python -I script/sc2_build/cht2chs.py           # 只跑 CHT → CHS（OpenCC + 词表）
python -I script/sc2_build/fix_cjk_spaces.py    # 去 CJK 与数字/西文间空格
python -I script/sc2_build/font_coverage.py     # 检查字体 cmap 对文本的覆盖
python -I script/sc2_build/prepare_wsf.py       # WSF 4 个英文 int 差异 → csv/wsf（只核对，不部署）
python -I script/sc2_build/wsf_diff_report.py   # 生成差异报告
```

- 规模与规则：官英 2681 键 + 2 个 WSF 兼容键；2636 键有官繁译文，45 键保留英文；
  重复键在官英里本就存在。官方简体包有删改，不采用。
- 部署目标是覆盖层 `system/update/Localization/English/*.int`（UTF-16LE+BOM，22 个文件）。
  **若之后重装/覆盖 WSF**，它会放回 4 个英文 `.int`，需再跑一次 `deploy.py text`。

## 2. 字幕表（talk / bark 框）

```
官方 CHT HUD.int [SubTitle]（4937 条，1032 空值）
        │ export_subtitle.py（键与空值的结构来自 CHT，非空值用审校后的 CHS）
        ▼
tool/SCPTFontASI/data/Subtitle_talk.txt → system/SC2Subtitle/Subtitle_talk.txt
```

```bash
python -I script/sc2_build/export_subtitle.py
```

格式：单文件 `[SubTitle]` 段，`十进制 id=文本`（`id = scene<<16 | SndResourceM mid`），
空值行保留。运行期只收非空 3905 条。

## 3. Speech 目录、音频重提取与 GEN / Whisper

```
temp/uc（EN AEPattern::Talk 反编译） + temp/uc_cht（CHT Speech(Localize(...))）
        │ export_speech_catalog.py（只出关卡文本键）
        ▼
tool/SCPTFontASI/data/Subtitle_speech.txt → system/SC2Subtitle/Subtitle_speech.txt

temp/uc_cht Speech 对白
        │ export_speech.py → temp/voices/<Package>.<Key>.wav（冲突：<Package>.<Section>.<Key>.wav）
        │                    + speech_manifest.tsv / speech_collisions.tsv
        │ export_voices.py → temp/voices/<ID>.wav（按 [SubTitle] 数字 ID）+ manifest.tsv
        ▼
temp/whisper_in → Whisper → temp/whisper_out/<stem>.text
        │ build_gen.py
        ▼
localization/txt/GEN/*.int（22 个）+ GEN/audio_text/*.int + GEN/speech_audio_text.tsv
```

```bash
python -I script/sc2_build/export_speech_catalog.py
python -I script/sc2_build/export_speech.py     # 1281 个 speech wav（+示例别名硬链接）
python -I script/sc2_build/export_voices.py     # 3904 个 talk wav
python -I script/sc2_build/scene_bank_mid.py    # 辅助：scene → 角色包关联
python -I script/sc2_build/build_gen.py --whisper-out temp/whisper_out
```

Whisper 批量转写（在 Subtitle Edit 的 `SpeechToText/Purfview-Faster-Whisper-XXL/` 目录下）：

```bat
faster-whisper-xxl.exe --batch_recursive --model distil-large-v3.5 --language en ^
  --output_format text --device cuda --input <temp\whisper_in> --output_dir <temp\whisper_out>
```

GEN 规则：主 GEN 以官方 EN 为底 + 2 个 WSF 兼容键 + 11 个 CHT-only `Speech_*`（官繁转简）+
4 个 P412 空键占位（共 2698 行），NPC 对白键由 Whisper 英文回填；`audio_text/` 同结构，
写入全部 CHT Speech 的转写；`speech_audio_text.tsv` 是对照索引。

## 4. 字体页与图集

```
WenQuanYi.Bitmap.Song.16px.ttf（默认字幕字体）
        │ gen_atlas.py（--ttf/--txt）
        ▼
data/atlas_<px>.bgra + data/metrics_<px>.txt（8 套字号：12/14/16/18/24/28/32/36）

WenQuanYi.Bitmap.Song.13px/16px.ttf + 官繁/官英 Engine.u 字体页（对比/原版区）
        │ gen_inject_pages.py
        ▼
tool/SCPTFontASI/SC2Subtitle/pages/<Font>.dxt3 + .tsv（4 套：EText/EHUD/ETitle/ETitleBold）
```

```bash
python -I script/scpt_font/gen_atlas.py
python -I script/scpt_font/extract_official_pages.py   # 仅分析：提取官繁字页做度量对比
python -I script/scpt_font/analyze_font_metrics.py
python -I script/scpt_font/gen_inject_pages.py
python -I script/scpt_font/verify_atlas.py
python -I script/scpt_font/bmf_to_atlas.py             # 备选：BMFont .fnt + 页图 → 图集
```

- 注入页 2048×512 DXT3：左上 512×256 保留原版英文页，CJK 从 x=512 起；
  4 套字体靠 `UObject::GetName` 识别。
- 字体文件本身（TTF）不随仓库分发（WenQuanYi Bitmap Song 为 GPLv2 + 字体嵌入例外）。

## 5. 插件编译、部署、打包

```bash
tools\build_asi.bat                             # 仓库内构建（MINHOOK_DIR/MINGW_BIN 可设）
python -I script/scpt_asi/deploy.py asi         # 部署 ASI / yaml / 数据表 / pages
python -I script/scpt_asi/deploy.py text        # 部署 update/Localization/English/*.int
python -I script/scpt_asi/deploy.py loading     # 部署载入图（有则带上）
python -I script/scpt_asi/deploy.py status|rollback
python -I script/scpt_asi/pack_chs.py           # 组装 out/CHS
python -I script/scpt_asi/pack_optional.py      # out/optional/{WSF,Goldberg}
python -I script/scpt_asi/clean_game_dir.py     # 清理游戏 system 的历史残留（只搬走）
```

部署后游戏目录形态：

```
<游戏>/system/
  dinput8.dll / msacm32.dll / msvfw32.dll       Ultimate ASI Loader（或 WSF 自带 UAL）
  SC2Subtitle.asi
  global.ini                                     [FileLoader] OverloadFromFolder=update
  SC2Subtitle/{SC2Subtitle.yaml, *.ttf, Subtitle_talk.txt, Subtitle_speech.txt, pages/, VideoSubs/}
  update/Localization/English/*.int              22 个简中覆盖文件
  dump/SC2Subtitle.log(.prev) / SC2Subtitle_crash_*.txt/.dmp
```

### WSF 共存

1. 先装 WSF（`out/optional/WSF` = 官方 release 基底，仅替换为简中兼容版 ASI）；
2. 再装本补丁（`out/CHS`），**跳过本包的 `dinput8.dll`**（保留 Xidi）；其余覆盖；
3. 若 WSF 覆盖层把 `update/...` 换回英文，重跑 `deploy.py text`。

## 6. 冒烟 / 回归

```bash
python -I script/scpt_asi/smoke_check.py              # 产物/数据/最新日志断言（只读）
python -I script/scpt_asi/smoke_check.py --skip-log
```

C++ 冒烟（MinGW 编译，不启动游戏；源在 `tools/scpt_asi/smoke/`）：

```bash
g++ -O2 -std=c++17 -DWIN32 -D_WIN32 -Itool/SCPTFontASI/src ^
    -o temp/smoke_test/smoke.exe script/scpt_asi/smoke/smoke_core.cpp ^
    tool/SCPTFontASI/src/core/log.cpp -static -static-libgcc -static-libstdc++

g++ -O2 -std=c++17 -DWIN32 -D_WIN32 -Itool/SCPTFontASI/src -Itool/MinHook/include ^
    -o temp/smoke_test/crash_test.exe script/scpt_asi/smoke/smoke_crash.cpp ^
    tool/SCPTFontASI/src/core/log.cpp tool/SCPTFontASI/src/core/crash.cpp ^
    temp/scptfont_obj/{buffer,hook,trampoline,hde32,hde64}.o ^
    -static -static-libgcc -static-libstdc++
```

- `smoke_core.cpp`：模块注册表顺序/失败跳过/逆序 shutdown/容量上限；日志轮转、`Tail()`、
  `Shutdown` 后重新 `Init`。
- `smoke_crash.cpp`：`plain / late / manual / manual2 / terminate` 五种模式，验证 UEF 接管、
  late override 后仍落盘并调用原 filter、MiniDump 写出。
- `smoke_check.py`：三处 ASI/数据文件哈希一致；`Subtitle_talk.txt` 4937/3905；
  `Subtitle_speech.txt` 689/673；pages 24 个；update `.int` 22 个（20 个含中文，2 个本身无中文）；
  以及最新 `SC2Subtitle.log` 的 GMalloc 切换、4 套 `INJECT OK`、闸门命中、无新崩溃等断言。

## 7. 运行期日志检查

```
[+ms][HH:MM:SS.mmm][T=tid][I] === SC2Subtitle.asi v1.2.8 loaded ===
[MOD] init complete (4 modules)
GMalloc: object 65d032e4 -> 1068b420
INJECT OK font=... (ETitleBoldFont/ETitleFont/ETextFont/EHUDFont)
P2 renderDev=... caller=WinDrv.DLL+0xF64E
[VID] open name=..\videos\Intro.bik ... caller=D3DDrv.DLL+0x9977A
[GATE] main speech hit / bark hit / main speech consumed
```

- 无 `INJECT OK` / 有 `GMalloc chars failed` → 字体注入失败，中文会错位。
- `P2 SetRes redundant ... -> skip` 表示同分辨率重复 SetRes 被跳过（见分析 §8）。
- 崩溃文件：`system/dump/SC2Subtitle_crash_<ts>.txt/.dmp`；上一轮日志在 `SC2Subtitle.log.prev`。
