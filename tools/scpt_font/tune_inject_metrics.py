# -*- coding: utf-8 -*-
"""按官繁字形度量扫描思源黑体参数（px / 字重 / 二值化阈值）。

与 gen_inject_pages.py 同一套绘制语义（统一基线 anchor="ls" + 阈值二值化），
对同一批 CJK 字符统计 ink / hrun / vrun / padT / padB，和官繁字体页逐字对比打分。
（抽样 60 个高频 CJK，官繁与思源用同一字符集，保证可比。）

输出：package/ref/font_pages_cht/metrics_tuned.txt
用法：python -I script/scpt_font/tune_inject_metrics.py
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

import analyze_font_metrics as A  # noqa: E402

TTF = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "localization", "SourceHanSansSC-VF.ttf")
_SERIF = "Serif" in os.path.basename(TTF)
OUT = os.path.join(ROOT, "package", "ref", "font_pages_cht",
                   "metrics_tuned_serif.txt" if _SERIF else "metrics_tuned.txt")

FONTS = {
    "Engine_ETextFont":      (128, 15, 16, [15, 650, 0, 80]),
    "Engine_EHUDFont":       (128, 15, 16, [15, 650, 0, 80]),
    "Engine_ETitleFont":     (64, 16, 20, [16, 320, 2, 80]),
    "Engine_ETitleBoldFont": (64, 16, 20, [16, 320, 2, 80]),
}
SAMPLE = 80
TXT_DIR = os.path.join(ROOT, "localization", "txt", "CHS")


import re  # noqa: E402

_BIN = bytes(1 if v > 127 else 0 for v in range(256))
_ONE = re.compile(b"\x01+")


def cell_stats(cell):
    w, h = cell.size
    m = cell.tobytes().translate(_BIN)          # 0/1，C 速度
    ink = m.count(1)
    hruns = [len(r) for y in range(h) for r in _ONE.findall(m[y * w:(y + 1) * w])]
    vruns = [len(r) for x in range(w) for r in _ONE.findall(m[x::w])]
    lo = m.find(b"\x01")
    hi = m.rfind(b"\x01")
    top = lo // w if lo >= 0 else 0
    bottom = (hi // w) if hi >= 0 else 0
    avg = lambda a: (sum(a) / float(len(a))) if a else 0.0
    return {"ink": ink / float(w * h), "hrun": avg(hruns), "vrun": avg(vruns),
            "padT": float(top), "padB": float(h - 1 - bottom)}


def render_cell(ch, px, weight, cw, chh, top, thresh):
    f = ImageFont.truetype(TTF, px)
    try:
        f.set_variation_by_axes([weight])
    except Exception:
        pass
    ascent, _ = f.getmetrics()
    ref = f.getbbox("我")
    baseline = top + ascent - ref[1]
    cell = Image.new("L", (cw, chh), 0)
    ImageDraw.Draw(cell).text((0, baseline), ch, font=f, fill=255, anchor="ls")
    if thresh:
        cell = cell.point(lambda v: 255 if v >= thresh else 0)
    return cell


def top_cps(limit):
    """按游戏文本词频取常用 CJK（避免抽到扩展 A 区生僻字导致度量失真）。"""
    from collections import Counter
    c = Counter()
    for fn in os.listdir(TXT_DIR):
        if not fn.lower().endswith(".int"):
            continue
        raw = open(os.path.join(TXT_DIR, fn), "rb").read()
        t = raw[2:].decode("utf-16-le", "replace") if raw[:2] == b"\xff\xfe" else raw.decode("utf-8", "replace")
        for ch in t:
            if 0x4E00 <= ord(ch) <= 0x9FFF:
                c[ord(ch)] += 1
    return [cp for cp, _ in c.most_common(limit)]


def official_cells(font, cpp, cps, cw, chh):
    chars = A.load_chars(font)
    remap = A.load_remap(font)
    pages = {}
    out = []
    for cp in cps:
        g = remap.get(cp)
        if g is None or g < 0 or g >= len(chars):
            continue
        u, v, w, h = chars[g]
        p = g // cpp
        if p not in pages:
            pages[p] = Image.open(os.path.join(A.ROOT_PAGES, font, "page_%02d.png" % p)).convert("L")
        r = A.run_stats(pages[p], (u, v, w, h))
        if r:
            out.append({"ink": r[0], "hrun": r[2], "vrun": r[3], "padT": r[5], "padB": r[7]})
    return out


def mean_stats(vals):
    n = float(len(vals))
    return {k: sum(v[k] for v in vals) / n for k in ("ink", "hrun", "vrun", "padT", "padB")}


def score(cur, off):
    rel = lambda a, b, floor: abs(a - b) / max(floor, b)
    return (rel(cur["ink"], off["ink"], 0.05) + rel(cur["hrun"], off["hrun"], 0.5)
            + rel(cur["vrun"], off["vrun"], 0.5)
            + 0.5 * abs(cur["padT"] - off["padT"]) + 0.5 * abs(cur["padB"] - off["padB"]))


def fmt(c):
    return ("ink=%.3f hrun=%.2f vrun=%.2f padT=%.1f padB=%.1f"
            % (c["ink"], c["hrun"], c["vrun"], c["padT"], c["padB"]))


def main():
    lines = []
    w = lines.append
    w("官繁 vs 思源黑体 SC：注入页参数扫描（统一基线 + 二值化，cell 与游戏一致）")
    w("TTF=%s" % TTF)
    w("score 越小越接近官繁；hrun/vrun=横/竖笔画平均厚度（px），padT/padB=cell 内上下留白")
    w("")
    for font, (cpp, cw, chh, cur_cfg) in FONTS.items():
        remap = A.load_remap(font)
        chars = A.load_chars(font)
        common = top_cps(400)
        cps = [cp for cp in common if cp in remap and 0 <= remap[cp] < len(chars)][:SAMPLE]
        off = mean_stats(official_cells(font, cpp, cps, cw, chh))
        w("== %s  cell=%dx%d  官繁: %s" % (font, cw, chh, fmt(off)))

        cpx, cwt, ctop, cthr = cur_cfg
        cur = mean_stats([cell_stats(render_cell(chr(cp), cpx, cwt, cw, chh, ctop, cthr))
                          for cp in cps])
        w("  当前 px=%d w=%d top=%d thr=%d -> %s score=%.2f"
          % (cpx, cwt, ctop, cthr, fmt(cur), score(cur, off)))

        best = []
        px_range = (13, 14, 15, 16)
        wt_range = range(300, 901, 50) if _SERIF else range(400, 801, 50)
        thr_range = (0, 96, 128, 160) if _SERIF else (0, 80, 128)
        for px in px_range:
            for wt in wt_range:
                for thr in thr_range:
                    st = mean_stats([cell_stats(render_cell(chr(cp), px, wt, cw, chh, ctop, thr))
                                     for cp in cps])
                    best.append((score(st, off), px, wt, thr, st))
        best.sort(key=lambda x: x[0])
        for s, px, wt, thr, st in best[:5]:
            w("  best px=%d w=%d thr=%d -> %s score=%.2f" % (px, wt, thr, fmt(st), s))
        w("")
        print("\n".join(lines[-8:]), flush=True)
    open(OUT, "w", encoding="utf-8", newline="\n").write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
