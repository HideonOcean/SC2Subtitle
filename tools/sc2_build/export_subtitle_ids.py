#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Extract the official Traditional-Chinese [SubTitle] table into an id -> text file.

The key is the same one the official CHT build uses at runtime:
    id = (scene << 16) | row
and it is exactly the editorId that SNDDSound3DDLL hands to
vEnterTrackingSample() (see 工作要点.md §11.73/§11.74).

Usage:
  python -I export_subtitle_ids.py [HUD.int] [--out=data/subtitle_id.txt]

Default input: package/ref/sc2_hanhua_ref/system/Localization/English/HUD.int (UTF-16)
Output format (what SC2Subtitle.asi parses):
    <decimal id> \t <text>
"""
import os
import sys


def arg(name, default=None):
    for a in sys.argv[1:]:
        if a.startswith("--" + name + "="):
            return a.split("=", 1)[1]
    return default


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    src = args[0] if args else os.path.join("temp", "sc2_hanhua_ref", "system",
                                            "Localization", "English", "HUD.int")
    out = arg("out", os.path.join("data", "subtitle_id.txt"))
    if not os.path.isfile(src):
        print("missing: " + src)
        return 2

    raw = open(src, "rb").read()
    if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
        text = raw.decode("utf-16")
    else:
        try:
            text = raw.decode("utf-8")
        except UnicodeDecodeError:
            text = raw.decode("gbk", "replace")

    rows = []
    in_section = False
    for line in text.splitlines():
        s = line.strip().strip("﻿")
        if s.startswith("[") and s.endswith("]"):
            in_section = (s == "[SubTitle]")
            continue
        if not in_section or "=" not in s:
            continue
        k, v = s.split("=", 1)
        k = k.strip()
        if k.isdigit() and v.strip():
            rows.append((int(k), v.strip()))

    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("# 官方繁体 HUD.int [SubTitle]：id<TAB>文本（id = scene<<16|row）\n")
        f.write("# 由 script/sc2_build/export_subtitle_ids.py 生成，勿手改\n")
        for i, t in rows:
            f.write("%d\t%s\n" % (i, t))

    scenes = sorted({i >> 16 for i, _ in rows})
    print("entries=%d scenes=%d -> %s" % (len(rows), len(scenes), out))
    print("scene range 0x%02X..0x%02X" % (scenes[0], scenes[-1]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
