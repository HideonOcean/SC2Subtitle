#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把当前汉化补丁组装到 out/CHS（按游戏目录结构，可直接覆盖到游戏根目录）。

结构：
  out/CHS/system/
      dinput8.dll                  Ultimate ASI Loader（ASI 注入）
      SC2Subtitle.asi              本插件（v1.2.8）
      global.ini                   FileLoader 覆盖层配置（OverloadFromFolder=update）
      SC2Subtitle/
          SC2Subtitle.yaml         运行期配置
          WenQuanYi.Bitmap.Song.16px.ttf   字幕/兜底字体（默认）
          SourceHanSansSC-VF.ttf   备用字体
          Subtitle_talk.txt         talk 字幕表（官方 [SubTitle] 4937 条，含空值）
          Subtitle_speech.txt       speech 关卡文本键目录（689 行）
          pages/                   注入页 <Font>.dxt3/.tsv + 字幕图集 atlas_*/metrics_*
          VideoSubs/*.srt          过场视频字幕（有则带上）
      update/Localization/English/*.int       简中文本覆盖层
      update/LoadingScreens/English/*.tga     载入图覆盖层（有则带上）

用法：
  python -I script/scpt_asi/pack_chs.py                 # 不含 Goldberg
  python -I script/scpt_asi/pack_chs.py --goldberg      # 附带 Goldberg（从 backup 解出）
"""
import os
import shutil
import sys
import zipfile

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\system"
OUT = os.path.join(ROOT, "out", "CHS")
SYS = os.path.join(OUT, "system")
GOLDBERG_ZIP = os.path.join(ROOT, "backup", "Goldberg_r2_extended_v0.5.zip")

TOP_FILES = ["dinput8.dll", "SC2Subtitle.asi", "global.ini"]
DATA_FILES = ["SC2Subtitle.yaml", "WenQuanYi.Bitmap.Song.16px.ttf", "Subtitle_talk.txt", "Subtitle_speech.txt"]

README = """SCPT 简体中文补丁（安装说明）

版本：SC2Subtitle.asi v1.2.8
适用：Steam 版《细胞分裂：明日潘多拉》(Splinter Cell: Pandora Tomorrow)

安装
  1. 备份游戏 system 目录中的原文件（至少 Localization\\English 下的 .int）。
  2. 把本目录下的 system 文件夹内容覆盖到：
        <游戏>\\system\\
     即 dinput8.dll、SC2Subtitle.asi、global.ini、SC2Subtitle\\、update\\。
  3. 启动游戏即可；日志在 <游戏>\\system\\dump\\SC2Subtitle.log。

说明
  - 文本：update\\Localization\\English\\*.int（22 个，官方繁体逐键转简体；
          官繁没有的键保留英文，WSF 新增键同样保留英文）。
  - 字体：4 套引擎字体页注入（DXT3，2048×512），中文由引擎自己排版绘制。
  - 字幕：SCSC 式双框——主字幕框 = SPEECH（Subtitle_speech.txt 按类名+声音名用游戏
          Localize 取样关卡文本，官方繁中特意实现的 NPC 对白）+ 非 bark TALK（[SubTitle]）；
          bark 框 = EPawn::_Talk 独立调用（bark，查 [SubTitle] + * 装饰）；两框互不打断。
          默认字体 WenQuanYi.Bitmap.Song.16px.ttf。
  - 过场视频：SC2Subtitle\\VideoSubs\\<视频名>.srt（UTF-8）。
  - 载入图：update\\LoadingScreens\\English\\*.tga（640×480）。
  - Ubisoft Connect / Uplay 覆盖层兼容性仍在验证；如果进游戏闪退，可先把
    Ubisoft Connect 的“游戏内覆盖”关掉再试。

与 ThirteenAG 宽屏补丁（Widescreen/Fusion Fix）共用
  - 先安装宽屏补丁，再安装本补丁；**不要覆盖宽屏补丁的 dinput8.dll**（那是 Xidi 手柄修复）。
    宽屏补丁自带 Ultimate ASI Loader（msacm32.dll/msvfw32.dll），会加载本补丁的
    SC2Subtitle.asi；本补丁的 global.ini 仍负责 update 覆盖层。
  - 若本补丁已装过 dinput8.dll，再装宽屏补丁会把它替换成 Xidi，属正常现象。
  - 宽屏补丁的 update/GUI.u 必须保留；本补丁的 HUD.int 已保留
    CHECKPOINT/CHECKPOINTNAME 两个键（英文原值，不翻译），覆盖安装后检查点仍可显示。
  - 官繁没有对应文本的键（包括 WSF 新增文本）一律保留英文，不做机器翻译。
  - 本包是唯一 CHS 发布包；已装宽屏补丁时，安装时跳过 dinput8.dll 即可。
"""


def copy_tree(src, dst, exts):
    n = 0
    total = 0
    if not os.path.isdir(src):
        return n, total
    os.makedirs(dst, exist_ok=True)
    for name in sorted(os.listdir(src)):
        s = os.path.join(src, name)
        if not os.path.isfile(s):
            continue
        if exts and not name.lower().endswith(exts):
            continue
        d = os.path.join(dst, name)
        shutil.copy2(s, d)
        n += 1
        total += os.path.getsize(s)
    return n, total


def main():
    want_goldberg = "--goldberg" in sys.argv[1:]
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    os.makedirs(SYS, exist_ok=True)
    total = 0
    miss = []

    for n in TOP_FILES:
        s = os.path.join(GAME, n)
        if not os.path.isfile(s):
            miss.append(n)
            continue
        shutil.copy2(s, os.path.join(SYS, n))
        total += os.path.getsize(s)

    sub = os.path.join(SYS, "SC2Subtitle")
    os.makedirs(sub, exist_ok=True)
    for n in DATA_FILES:
        s = os.path.join(GAME, "SC2Subtitle", n)
        if not os.path.isfile(s):
            miss.append("SC2Subtitle/" + n)
            continue
        shutil.copy2(s, os.path.join(sub, n))
        total += os.path.getsize(s)

    npg, bpg = copy_tree(os.path.join(GAME, "SC2Subtitle", "pages"),
                         os.path.join(sub, "pages"), (".dxt3", ".tsv", ".bgra", ".txt"))
    total += bpg
    nvid, bvid = copy_tree(os.path.join(GAME, "SC2Subtitle", "VideoSubs"),
                           os.path.join(sub, "VideoSubs"), (".srt",))
    total += bvid

    # 文本层：从项目基底取，避免把游戏 update 里残留的 WSF 覆盖层打进包
    nint, bint = copy_tree(os.path.join(ROOT, "localization", "txt", "CHS"),
                           os.path.join(SYS, "update", "Localization", "English"), (".int",))
    # 载入图只从本项目目录复制，避免把游戏里已有的官繁/第三方载入图误打进 CHS 包
    nload, bload = copy_tree(os.path.join(ROOT, "localization", "loading", "English"),
                             os.path.join(SYS, "update", "LoadingScreens", "English"), (".tga",))
    total += bint + bload

    if want_goldberg:
        if not os.path.isfile(GOLDBERG_ZIP):
            miss.append("Goldberg zip")
        else:
            with zipfile.ZipFile(GOLDBERG_ZIP) as z:
                cand = [n for n in z.namelist() if n.lower().endswith("upc_r2_loader.dll")]
                if not cand:
                    miss.append("Goldberg upc_r2_loader.dll")
                else:
                    with z.open(cand[0]) as src, open(os.path.join(SYS, "upc_r2_loader.dll"), "wb") as dst:
                        shutil.copyfileobj(src, dst)
                    total += os.path.getsize(os.path.join(SYS, "upc_r2_loader.dll"))

    with open(os.path.join(OUT, "安装说明.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(README)

    print("out: %s" % OUT)
    print("dll/asi=%d  data=%d  pages=%d  video=%d  int=%d  loading=%d  total=%.1f MB"
          % (len(TOP_FILES) - len([m for m in miss if "/" not in m]),
             len(DATA_FILES) - len([m for m in miss if m.startswith("SC2Subtitle/")]),
             npg, nvid, nint, nload, total / 1048576.0))
    if miss:
        print("MISSING:", miss)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
