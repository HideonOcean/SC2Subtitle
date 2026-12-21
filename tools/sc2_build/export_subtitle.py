# -*- coding: utf-8 -*-
"""生成 SC2Subtitle\\Subtitle_talk.txt（只含官方 [SubTitle] 表）。

来源：官方繁体 HUD.int 的 [SubTitle] 段，行 1280–6218（4937 条键值，其中 1032 条空值）。
**空值必须保留**（key= 后面没有文本）——它们代表官方表里“该事件无字幕”，
运行时不显示，但保留下来才能和官方表逐行对照。

格式：
    # 头部注释（说明标签与字段）
    [SubTitle]
    [##] 4937 条：官方繁体 [SubTitle]（含 1032 条空值）
    <十进制 key>=<简体文本>

    * key = scene<<16 | SndResourceM mid（十进制），与 SND 事件 id 一致。
    * 文本优先取已审校的 CHS HUD.int 同行同键；缺失时才走 OpenCC t2s + 词表。
    * `#` / `[##]` 开头的行是注释，插件忽略。
"""
import os
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
import cht2chs as C  # noqa: E402

SRC = os.path.join(ROOT, "localization", "txt", "CHT", "HUD.int")
SRC_CHS = os.path.join(ROOT, "localization", "txt", "CHS", "HUD.int")
TERMS = os.path.join(ROOT, "localization", "cht2chs_terms.tsv")
OUT = os.path.join(ROOT, "tool", "SCPTFontASI", "data", "Subtitle_talk.txt")

LINE_FIRST = 1280
LINE_LAST = 6218


def load_subtitle():
    """以官方繁体 HUD.int 的行区间为准；文本优先取已审校的简体工作副本。"""
    cht = C.decode(open(SRC, "rb").read()).splitlines()
    chs = C.decode(open(SRC_CHS, "rb").read()).splitlines() if os.path.isfile(SRC_CHS) else []
    if len(cht) < LINE_LAST:
        raise SystemExit("HUD.int 行数不足：%d < %d" % (len(cht), LINE_LAST))
    cc = C.opencc.OpenCC("t2s")
    terms = C.load_terms(TERMS)
    rows = []
    empty = 0
    for n in range(LINE_FIRST, LINE_LAST + 1):
        s = cht[n - 1].strip()
        if "=" not in s:
            continue
        k, _, v = s.partition("=")
        k = k.strip()
        if not k.isdigit():
            continue
        key = int(k)
        v = v.strip()
        reviewed = ""
        if n - 1 < len(chs) and "=" in chs[n - 1]:
            k2, _, v2 = chs[n - 1].partition("=")
            if k2.strip() == k:
                reviewed = v2.strip()
        if reviewed:
            v = reviewed
        elif v:
            v = cc.convert(v)
            for a, b in terms:
                if a in v:
                    v = v.replace(a, b)
            v, _ = C.clean_span(v)
        if not v:
            empty += 1
        rows.append((key, v))
    return rows, empty


def main():
    subs, empty = load_subtitle()
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("# SC2Subtitle 字幕表（简体中文）\n")
        fh.write("# 编码：UTF-8 无 BOM；换行 LF。插件每次启动读取本文件。\n")
        fh.write("# 生成：python -I script/sc2_build/export_subtitle.py（不要手改本文件）\n")
        fh.write("# 来源：官方繁体 HUD.int [SubTitle] 段，行 %d-%d（%d 条键值，其中 %d 条空值保留）\n"
                 % (LINE_FIRST, LINE_LAST, len(subs), empty))
        fh.write("#\n")
        fh.write("# 数据段与行格式：\n")
        fh.write("#   [SubTitle]  逐句字幕：十进制 key=文本\n")
        fh.write("#              key = scene<<16 | SndResourceM mid（与 SND 事件 id 一致）\n")
        fh.write("#   [##]        注释标记：任何以 # 或 [##] 开头的行都是注释，插件直接忽略。\n")
        fh.write("# 空值：`key=` 表示官方表该项没有文本（运行时不显示），保留空行便于逐行对照；\n")
        fh.write("#      不要删行，否则会失去与官方 HUD.int 的行号对应。\n")
        fh.write("\n[SubTitle]\n")
        fh.write("[##] %d 条：官方繁体 [SubTitle]（含 %d 条空值）\n" % (len(subs), empty))
        for k, v in subs:
            fh.write("%d=%s\n" % (k, v))
    print("subtitle: %d sub (%d empty) -> %s" % (len(subs), empty, OUT))


if __name__ == "__main__":
    main()
