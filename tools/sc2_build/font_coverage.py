# -*- coding: utf-8 -*-
"""检查字体 cmap 对 SCPT .int 文本的覆盖（CJK 字符集）。"""
import argparse
import glob
import os
import sys
from collections import Counter

from fontTools.ttLib import TTFont
import opencc

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def decode(raw: bytes) -> str:
    if raw[:2] == b"\xff\xfe":
        return raw[2:].decode("utf-16-le")
    if raw[:2] == b"\xfe\xff":
        return raw[2:].decode("utf-16-be")
    for enc in ("utf-8-sig", "gbk", "cp950"):
        try:
            return raw.decode(enc)
        except UnicodeDecodeError:
            continue
    raise UnicodeDecodeError("unknown", raw, 0, len(raw), "无法识别编码")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--text-dir", default=os.path.join(ROOT, "localization", "txt", "CHS"))
    ap.add_argument("--font", default=os.path.join(ROOT, "localization", "SourceHanSansSC-VF.ttf"))
    ap.add_argument("--t2s", action="store_true", help="先把文本按 t2s 转换再统计（检查简中覆盖）")
    ap.add_argument("--miss", action="store_true", help="列出缺失字符")
    args = ap.parse_args()

    cc = opencc.OpenCC("t2s") if args.t2s else None
    chars = Counter()
    for path in glob.glob(os.path.join(args.text_dir, "*.int")):
        text = decode(open(path, "rb").read())
        if cc:
            text = cc.convert(text)
        chars.update(c for c in text if 0x4e00 <= ord(c) <= 0x9fff)
    total = len(chars)
    font = TTFont(args.font)
    cmap = font.getBestCmap() or {}
    missing = sorted((c for c in chars if ord(c) not in cmap), key=lambda c: -chars[c])
    print(f"文本目录: {args.text_dir}")
    print(f"字体: {args.font}")
    print(f"唯一 CJK 字符: {total}; 覆盖: {total-len(missing)}/{total} = {100*(total-len(missing))/total:.2f}%")
    if missing:
        print(f"缺字 {len(missing)} 个（总出现 {sum(chars[c] for c in missing)} 次）：")
        if args.miss:
            for c in missing:
                print(f"  {c} U+{ord(c):04X} x{chars[c]}")
        else:
            print("  " + "".join(missing[:200]))
        sys.exit(1)


if __name__ == "__main__":
    main()
