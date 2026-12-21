# WidescreenFixesPack (WSF) 简中 HUD 兼容补丁说明

上游：[ThirteenAG/WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack) `scpt` release。
本项目使用基线：**release `SplinterCellPandoraTomorrow.WidescreenFix.zip`（SHA-256 `fe75d8ed…5efdff8`，
2026-09-25），对应源码 commit `2c176e1`（2026-09-25）**。上游 master 自 2026-11-02 改名/重构为
`SplinterCellPandoraTomorrow.FusionFix`，与本补丁验证过的基线不是同一工程；不要把此补丁套到新版。

本仓库不保存 WSF 源码或二进制；这里只记录在本地工作区对 WSF 源码做过的 2 处简中兼容改动
（文件：`source/SplinterCellPandoraTomorrow.WidescreenFix/WidescreenHUD.ixx`）。

## 背景

WSF 的宽屏 HUD 通过 `WidescreenHud(offsetX1, offsetX2, offsetY1, offsetY2, color)` 里的若干 matcher
识别“这块字/图是不是 HUD 的某元素”，再决定左移/缩放。这些 matcher 的坐标范围是按英文原版
（`ETextFont` VSize=14）的像素框写死的；简中字体注入后 CJK 字形 VSize=16，文字的外框与英文
不同，导致部分中文元素识别不到、不随 HUD 平移。

## 改动 1：`IsWeaponNameText`（右下角装备名）

原条件（英文）：`X >= 491`、`Y1 == 423`、`Y2 == 437 或 438`。
简中：(1) CJK 行高 16 → 装备名落在 `Y ≈ 422..439`；(2) 最长装备名缩写居中后可左移到 `X ≈ 489`。

```cpp
inline bool IsWeaponNameText(uint32_t offsetX1, uint32_t offsetX2, uint32_t offsetY1, uint32_t offsetY2, FColor color)
{
    return offsetX1 >= 470 && offsetX1 <= 610 &&
        offsetY1 >= 420 && offsetY1 <= 426 &&
        offsetY2 >= 435 && offsetY2 <= 442;
}
```

## 改动 2：`IsTopDialogueMenuText`（左上角通信框文字）

原条件：`offsetX1 >= 52 && offsetY1 >= 43 && offsetY2 <= 185 && (颜色匹配)`。
超过 3 行的消息由 `PixelScrollText` 绘制，滚动首行画在 `Y = 43 - iPartialPixels`（约 30..42），
原下界会让滚动首行留在 4:3 的 X 位置、与已左移的框错位。

```cpp
inline bool IsTopDialogueMenuText(uint32_t offsetX1, uint32_t offsetX2, uint32_t offsetY1, uint32_t offsetY2, FColor color)
{
    return offsetX1 >= 52 &&
        offsetY1 >= 27 && offsetY2 <= 185 &&
        (color.RGBA == 0xFE425448 || color.RGBA == 0xFF506758 || color.RGBA == 0xFF425549);
}
```

其余 matcher（弹药、计时器、Addon 等）不动；数字/计时器仍用原版拉丁字形。

## 编译与使用（本地工作区）

- 生成工程：`premake5.exe vs2026` → `build/Win32.WidescreenFixesPack.slnx`
- 编译：`MSBuild build/SplinterCellPandoraTomorrow.WidescreenFix.vcxproj -p:Configuration=Release -p:Platform=Win32`
- 产物：`data/SplinterCellPandoraTomorrow.WidescreenFix/system/scripts/SplinterCellPandoraTomorrow.WidescreenFix.asi`
- 打包：`script/scpt_asi/pack_optional.py` → `out/optional/WSF`（官方 release 基底，仅替换兼容版 ASI）
- 安装顺序：先 WSF，再 `out/CHS`；装 CHS 时跳过其 `dinput8.dll`（保留 Xidi）。

## 注意

- 上游 `scpt` release 的下载资产自 2026-09-25 起没有更新；release 说明与 master 后续提交中
  未发现针对本项目遇到的 LoadMap/GC 崩溃（`Echelon.dll AEAIController::Destroy`）或 D3D8
  `SetRes` 崩溃的修复。关闭 WSF 后 LoadMap 崩溃未复现（单次观察，统计上不充分）。
- WSF 自带 4 个英文 `update/Localization/English/*.int`，会覆盖简中覆盖层；装完 WSF 后重跑
  `deploy.py text`（保留 `update/GUI.u`）。
- WSF 与 `SC2Subtitle.asi` 都会钩 `D3DRenderDevice::SetRes`（MinHook / safetyhook 叠加）。
