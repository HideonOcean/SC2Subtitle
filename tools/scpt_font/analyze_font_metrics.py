# -*- coding: utf-8 -*-
"""官繁字体页 vs 思源黑体：字形度量/观感对比（2026-12-15）。

输出：package/ref/font_pages_cht/metrics_report.txt
- 官繁：CJK 字形的 cell 尺寸、墨迹 bbox/占比、横/竖笔画平均厚度、上下留白
- 思源黑体 SC：同字符、候选 px/weight 下同样统计，给出最接近的 px/weight
"""
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ROOT_PAGES = os.path.join(ROOT, "package", "ref", "font_pages_cht")
TTF = os.path.join(ROOT, "localization", "SourceHanSansSC-VF.ttf")
OUT = os.path.join(ROOT_PAGES, "metrics_report.txt")

FONTS = {
    "Engine_ETextFont": 128,
    "Engine_EHUDFont": 128,
    "Engine_ETitleFont": 64,
    "Engine_ETitleBoldFont": 64,
}


def is_cjk(cp):
    return 0x4E00 <= cp <= 0x9FFF or 0x3400 <= cp <= 0x4DBF


def load_chars(font):
    p = os.path.join(ROOT_PAGES, font, "chars.tsv")
    rows = []
    for line in open(p, encoding="utf-8").read().splitlines()[1:]:
        if not line:
            continue
        a = line.split("\t")
        rows.append((int(a[1]), int(a[2]), int(a[3]), int(a[4])))
    return rows


def load_remap(font):
    p = os.path.join(ROOT_PAGES, font, "remap.tsv")
    m = {}
    for line in open(p, encoding="utf-8").read().splitlines()[1:]:
        if not line:
            continue
        a = line.split("\t")
        try:
            m[int(a[0], 16)] = int(a[1])
        except ValueError:
            pass
    return m


def run_stats(img, box):
    """返回 (ink_ratio, bbox, h_run, v_run, pad_l,t,r,b)。"""
    x, y, w, h = box
    crop = img.crop((x, y, x + w, y + h))
    px = crop.load()
    ink = []
    for yy in range(h):
        for xx in range(w):
            if px[xx, yy] > 127:
                ink.append((xx, yy))
    if not ink:
        return None
    xs = [p[0] for p in ink]; ys = [p[1] for p in ink]
    bb = (min(xs), min(ys), max(xs) + 1, max(ys) + 1)
    # 行/列 run 长度（只统计 ink run）
    hruns = []
    for yy in range(h):
        run = 0
        for xx in range(w):
            if px[xx, yy] > 127:
                run += 1
            elif run:
                hruns.append(run); run = 0
        if run:
            hruns.append(run)
    vruns = []
    for xx in range(w):
        run = 0
        for yy in range(h):
            if px[xx, yy] > 127:
                run += 1
            elif run:
                vruns.append(run); run = 0
        if run:
            vruns.append(run)
    avg = lambda a: (sum(a) / len(a)) if a else 0.0
    return (len(ink) / float(w * h), bb, avg(hruns), avg(vruns),
            bb[0], bb[1], w - bb[2], h - bb[3])


def official_stats(font, cpp, sample):
    chars = load_chars(font)
    remap = load_remap(font)
    pages = {}
    def page_img(p):
        if p not in pages:
            pages[p] = Image.open(os.path.join(ROOT_PAGES, font, "page_%02d.png" % p)).convert("L")
        return pages[p]
    vals = []
    for cp, g in remap.items():
        if not is_cjk(cp) or g < 0 or g >= len(chars):
            continue
        if len(vals) >= sample:
            break
        u, v, w, h = chars[g]
        img = page_img(g // cpp)
        r = run_stats(img, (u, v, w, h))
        if r:
            vals.append(r)
    return vals


def font_stats(px, weight, sample_cps):
    font = ImageFont.truetype(TTF, px)
    try:
        font.set_variation_by_axes([weight])
    except Exception:
        pass
    vals = []
    for cp in sample_cps:
        ch = chr(cp)
        adv = int(round(font.getlength(ch)))
        w, h = adv, px
        img = Image.new("L", (w, h), 0)
        d = ImageDraw.Draw(img)
        d.text((0, 0), ch, font=font, fill=255)
        r = run_stats(img, (0, 0, w, h))
        if r:
            vals.append(r)
    return vals


def summarize(vals):
    if not vals:
        return "no-data"
    n = len(vals)
    mean = lambda i: sum(v[i] for v in vals) / n
    return ("n=%d ink=%.3f hrun=%.2f vrun=%.2f padL=%.1f padT=%.1f padR=%.1f padB=%.1f"
            % (n, mean(0), mean(2), mean(3), mean(4), mean(5), mean(6), mean(7)))


def main():
    lines = []
    w = lines.append
    w("官繁字体页 vs 思源黑体 SC 度量对比")
    w("TTF=%s" % TTF)
    w("")
    for font, cpp in FONTS.items():
        chars = load_chars(font)
        remap = load_remap(font)
        cps = [cp for cp, g in remap.items() if is_cjk(cp) and 0 <= g < len(chars)][:300]
        off = official_stats(font, cpp, 300)
        w("== %s  cpp=%d  CJK=%d" % (font, cpp, len(cps)))
        w("  官繁: " + summarize(off))
        # 官方 VSize/USize 统计
        vs = sorted(set(chars[g][3] for cp, g in remap.items() if is_cjk(cp) and 0 <= g < len(chars)))
        us = [chars[g][2] for cp, g in remap.items() if is_cjk(cp) and 0 <= g < len(chars)]
        w("  VSize=%s USize(mean)=%.2f" % (vs, sum(us) / len(us) if us else 0))
        for px in (14, 16, 18, 20):
            for weight in (350, 400, 450):
                st = font_stats(px, weight, cps)
                w("  思源 px=%d w=%d: %s" % (px, weight, summarize(st)))
        w("")
    open(OUT, "w", encoding="utf-8", newline="\n").write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
