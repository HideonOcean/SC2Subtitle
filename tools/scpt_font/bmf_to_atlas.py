# -*- coding: utf-8 -*-
"""把 BMFont（snowb-bmf / BMFont / Hiero 等工具导出的 .fnt + 页图）转成
SC2Subtitle.asi 直接读的 atlas_<px>.bgra + metrics_<px>.txt。

用法：
    python script/scpt_font/bmf_to_atlas.py <page_16.fnt> [--px 16] [--solid 128]
        [--out tool/SCPTFontASI/data]

.fnt 支持文本格式（snowb-bmf 默认导出）。页图支持 PNG/TGA/BMP（PIL 能读的）。
--solid N：按亮度 >= N 二值化成 1-bit（对应官方 AntiAlias=0）；0 = 保留灰度。
"""
import argparse
import os
import re
import sys

from PIL import Image

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PAGE = 2048


def parse_fnt(path):
    info, common, pages, chars = {}, {}, {}, []
    with open(path, "r", encoding="utf-8") as fh:
        for line in fh:
            line = line.strip()
            if not line:
                continue
            tag, _, rest = line.partition(" ")
            kv = dict(re.findall(r'(\w+)=("[^"]*"|\S+)', rest))
            kv = {k: v.strip('"') for k, v in kv.items()}
            if tag == "info":
                info = kv
            elif tag == "common":
                common = kv
            elif tag == "page":
                pages[kv.get("id", "0")] = kv.get("file", "")
            elif tag == "char":
                chars.append(kv)
    return info, common, pages, chars


def load_page(fnt_path, name):
    base = os.path.dirname(os.path.abspath(fnt_path))
    p = os.path.join(base, name)
    if not os.path.exists(p):
        # 常见情况：导出时页图叫 page_16.png，.fnt 里写 page_16.tga
        stem = os.path.splitext(p)[0]
        for ext in (".png", ".tga", ".bmp", ".dds"):
            if os.path.exists(stem + ext):
                p = stem + ext
                break
        else:
            raise SystemExit("页图找不到: %s" % p)
    img = Image.open(p).convert("RGBA")
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("fnt")
    ap.add_argument("--px", type=int, default=0)
    ap.add_argument("--solid", type=int, default=128)
    ap.add_argument("--out", default=os.path.join(ROOT, "tool", "SCPTFontASI", "data"))
    a = ap.parse_args()

    info, common, pages, chars = parse_fnt(a.fnt)
    px = a.px or int(info.get("size", 16))
    W = int(common.get("scaleW", PAGE))
    H = int(common.get("scaleH", PAGE))
    line_h = int(common.get("lineHeight", px + 4))
    base = int(common.get("base", px))

    page_name = pages.get("0") or (list(pages.values())[0] if pages else "")
    img = load_page(a.fnt, page_name)
    if img.size != (W, H):
        W, H = img.size

    # 页图可能已经是白色+alpha（BMFont 常见），也可能只有灰度：统一取“覆盖率”
    if img.getextrema()[3][0] < 255:          # alpha 有变化 → 用 alpha
        cov = img.getchannel("A")
    else:
        cov = img.convert("L")
    if a.solid:
        cov = cov.point(lambda v: 255 if v >= a.solid else 0)

    white = Image.new("L", (W, H), 255)
    rgba = Image.merge("RGBA", (white, white, white, cov)).tobytes()
    bgra = bytearray(len(rgba))
    bgra[0::4] = rgba[2::4]
    bgra[1::4] = rgba[1::4]
    bgra[2::4] = rgba[0::4]
    bgra[3::4] = rgba[3::4]

    os.makedirs(a.out, exist_ok=True)
    with open(os.path.join(a.out, "atlas_%d.bgra" % px), "wb") as fh:
        fh.write(bgra)

    lines = ["%d %d %d %d %d" % (px, base, line_h - base, W, H)]
    for c in chars:
        lines.append("%s %s %s %s %s %s %s %s" % (
            c.get("id"), c.get("x", 0), c.get("y", 0), c.get("width", 0), c.get("height", 0),
            c.get("xoffset", 0), c.get("yoffset", 0), c.get("xadvance", 0)))
    with open(os.path.join(a.out, "metrics_%d.txt" % px), "w", encoding="ascii", newline="\n") as fh:
        fh.write("\n".join(lines) + "\n")

    print("OK px=%d glyphs=%d page=%dx%d out=%s" % (px, len(chars), W, H, a.out))


if __name__ == "__main__":
    main()
