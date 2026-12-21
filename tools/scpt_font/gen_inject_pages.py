# -*- coding: utf-8 -*-
"""生成运行时注入用的字体页（英文 Engine.u 的四套字体各一张 2048²）。

当前配置（2026-12-16）：四套字体都用长坂点宋 16 的原生位图（16px 下为纯 0/255 点阵，
CJK cell 16×16、拉丁 8×16，advance=cell 宽），不做阈值/字重/字号缩放。

字符集 = ASCII 0x20–0x7E + 所有文本源里的非 ASCII 可打印字符：
  localization/txt/CHS/*.int（已转换简中，主显示文本）
  localization/txt/CHT/*.int（官繁参考，防回退显示）
  tool/SCPTFontASI/data/Subtitle_talk.txt（字幕，含 （）、闲 等 .int 里没有的字）
当前约 2446 个字符 → 2048 宽 128 列 × 20 行 × 16px ≈ 320px 高度。

输出：package/ref/inject_pages/<font>.dxt1 / .tsv / .bgra / _preview.png
"""
import os
import re
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "scpt_font"))
import extract_official_pages as E  # noqa: E402

EN_PKG = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow", "system", "Engine.u")
EN_DUMP = os.path.join(ROOT, "package", "ref", "font_pages_en")
CHT_TXT = os.path.join(ROOT, "localization", "txt", "CHS")
# 2026-12-16：**只给简中字符生成新字形**，拉丁/数字/原版符号继续用原版字体的字形。
# 图集 2048×512：左上 (0,0)-(512,256) 预留“原版英文页”区域（运行时由 ASI 从原 UTexture
# 解码 P8/DXT1 后贴回；原版 Characters 的 StartU/StartV 不变），CJK 网格从 x=512 开始，
# 96 列 × 16px，实测 1699 个简中+标点占 18 行 ≈288px。
ATLAS_W, ATLAS_H = 2048, 512
PAGE_W, PAGE_H = 512, 256
CB16 = os.path.join(ROOT, "localization", "ChangBanDianSong-16-SC.ttf")
# 文泉驿点阵宋：1800 upem、CJK 前进 1500 单位；px18 渲染出 15px 点阵位图（0/255），advance=15，
# 正好对应官繁 15px 点阵网格（比长坂点宋 16px 每字少 1px，修复文本框溢出）。
WQY15 = os.path.join(ROOT, "localization", "WenQuanYi.Bitmap.Song.15px.ttf")
# 文泉驿点阵宋 14px：1500 upem、CJK 前进 1400 单位；px15 渲染出原生 14px 二值点阵（advance=14）。
# 官方正文 USize=15，但 15px 仍偶有文本框溢出，故正文改用 14px 网格（更窄 1px/字）。
WQY14 = os.path.join(ROOT, "localization", "WenQuanYi.Bitmap.Song.14px.ttf")
# 长坂点宋 12：px12 原生位图，advance=12、字形 13×13（无 14 宽字体时用 13 cell + adv13 避免裁边）。
CB12 = os.path.join(ROOT, "localization", "ChangBanDianSong-12.ttf")
# 文泉驿 13px/16px：upem 1500/1800，px15/px18 渲染出原生 13/16px 二值点阵（advance=13/16）。
WQY13 = os.path.join(ROOT, "localization", "WenQuanYi.Bitmap.Song.13px.ttf")
WQY12 = os.path.join(ROOT, "localization", "WenQuanYi.Bitmap.Song.12px.ttf")
WQY16 = os.path.join(ROOT, "localization", "WenQuanYi.Bitmap.Song.16px.ttf")
SERIF = os.path.join(ROOT, "localization", "SourceHanSerifSC-VF.ttf")
TTF = SERIF                                  # 默认字体（兜底）
OUT = os.path.join(ROOT, "package", "ref", "inject_pages")
FONT_TTF = {
    "ETextFont":      WQY13,
    "EHUDFont":       WQY13,
    "ETitleFont":     WQY16,
    "ETitleBoldFont": WQY16,
}

# font: (cell_w, cell_h, px, weight, top_pad, advance, thresh)
# top_pad：字形位图在 cell 内的上留白；长坂点宋的原生位图正好 16px 高，top=0 即贴顶。
# thresh：位图本身已是 0/255，阈值设 1 表示保留原样（0 会把背景也刷白）。
FONTS = {
    # 正文/ HUD：WQY 15px 点阵（px18 → 原生 15px 位图，advance 15，cell 15×16）
    "ETextFont":      (13, 16, 15, 650, 2, 13, 1),
    "EHUDFont":       (13, 16, 15, 650, 2, 13, 1),
    # 标题：官方 VSize20/16px，用文泉驿 16px 原生位图（px18 -> 16px）
    "ETitleFont":     (16, 20, 18, 650, 2, 16, 1),
    "ETitleBoldFont": (16, 20, 18, 650, 2, 16, 1),
}


def text_sources():
    """简中显示文本的源（CJK 字形只从这些源来；拉丁/符号回落原版字体）。"""
    srcs = []
    # 已转换的简中 .int（游戏 update/ 覆盖层，主要显示文本）
    for fn in os.listdir(CHT_TXT):
        if fn.lower().endswith(".int"):
            srcs.append(os.path.join(CHT_TXT, fn))
    # 字幕（ASI 直接读取，含 （）、闲 等在 .int 里没有的字）
    for name in ("Subtitle_talk.txt",):
        p = os.path.join(ROOT, "tool", "SCPTFontASI", "data", name)
        if os.path.isfile(p):
            srcs.append(p)
    return srcs


def extra_chars():
    """只取简中字符：CJK + 中文标点 + 全角形式。

    拉丁、数字、箭头 ←↑→↓ 等特殊符号**不生成**——它们在运行时回落到原版字体的字形
    （原版 Characters 保留，指向图集左上的原版页副本）。
    """
    out = set()
    for p in text_sources():
        raw = open(p, "rb").read()
        t = raw[2:].decode("utf-16-le", "replace") if raw[:2] == b"\xff\xfe" else raw.decode("utf-8", "replace")
        for ch in t:
            o = ord(ch)
            if 0x4E00 <= o <= 0x9FFF or 0x3400 <= o <= 0x4DBF or 0x3000 <= o <= 0x303F or 0xFF00 <= o <= 0xFFEF:
                out.add(ch)
    return sorted(out, key=ord)


# 兼容旧名（脚本里其他地方还引用 cjk_chars）
def cjk_chars():
    return extra_chars()


def draw_cell(ttf, c, cw, ch, px, weight, top, adv_default, thresh):
    """按统一基线把字形画进 cw×ch 的 cell，二值化后返回 (cell, advance)。

    以前是“墨迹框顶部对齐”(dy = top - bb[1])：汉字墨迹高，看着正常；但 '-'、'一'
    只有一条横线，墨迹框被顶到 cell 顶部，显示就悬空/顶格。这里改为所有字形共用
    同一条基线（以“我”的墨迹顶部 + top 留白确定基线位置）。
    """
    f = ImageFont.truetype(ttf, px)
    try:
        f.set_variation_by_axes([weight])
    except Exception:
        pass
    ascent, _ = f.getmetrics()
    ref = f.getbbox("我")           # (left, top, right, bottom)，相对顶端对齐绘制
    baseline = top + ascent - ref[1]
    # 水平 bearing：思源宋体有 100+ 个 CJK 字形墨迹左边界为 -1/-2（如 也、仓、企），
    # 直接画在 x=0 会把最左一列裁掉，看起来“笔画不齐”。按 bbox 左边界右移，右侧超出时再拉回。
    gb = f.getbbox(c) or (0, 0, 0, 0)
    dx = -gb[0] if gb[0] < 0 else 0
    if gb[2] + dx > cw:
        dx = cw - gb[2]
    cell = Image.new("L", (cw, ch), 0)
    ImageDraw.Draw(cell).text((dx, baseline), c, font=f, fill=255, anchor="ls")
    cell = cell.point(lambda v: 255 if v >= thresh else 0)
    o = ord(c)
    if o >= 0x2E80:
        # CJK/全角用官方 USize（15/16）。px 比 cell 小时 getlength 会小 1px，
        # 直接用会让中文排版比官繁窄。
        adv = adv_default
    else:
        adv = int(round(f.getlength(c)))
    return cell, max(1, adv)


def original_page(font):
    """从英文 Engine.u 提取原版字体页的 DXT3 数据（n == w*h 的 mip）。

    官方英文页是 **DXT3**（fmt=7）：8 字节 alpha（4bit/px）+ 8 字节白色块，
    解码后就是白字 + alpha 点阵。返回 (raw_blocks, w, h)。
    """
    sizes = E.exports_sizes(EN_PKG)
    pkg = open(EN_PKG, "rb").read()
    meta = open(os.path.join(EN_DUMP, "Engine_" + font, "page0_meta.txt"), encoding="utf-8", errors="replace").read()
    tex = re.search(r"^name=(.+)$", meta, re.M).group(1).strip()
    size, off = sizes[tex]
    blob = pkg[off:off + size]
    for p in range(0, min(300, len(blob) - 4)):
        skip = struct.unpack("<I", blob[p:p + 4])[0]
        if not (off <= skip <= off + size + 64):
            continue
        n, q = E.compact(blob, p + 4)
        if n <= 0 or n > size or q + n > len(blob):
            continue
        if abs(skip - (off + q + n)) > 16:
            continue
        dimpos = skip - off
        if dimpos + 10 > len(blob):
            continue
        w, h = struct.unpack("<ii", blob[dimpos:dimpos + 8])
        if w * h != n:
            continue
        return blob[q:q + n], w, h
    raise RuntimeError("P8 mip parse fail " + tex)


def dxt1_encode(mask):
    """mask: L 2048², >127 = 不透明；输出 DXT1（c0=0,c1=0xFFFF, index1/3）。"""
    w, h = mask.size
    px = mask.load()
    out = bytearray(w * h // 2)
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            bits = 0
            for y in range(4):
                for x in range(4):
                    if px[bx + x, by + y] > 127:
                        bits |= (1 << (2 * (y * 4 + x)))
                    else:
                        bits |= (3 << (2 * (y * 4 + x)))
            o = ((by // 4) * (w // 4) + bx // 4) * 8
            struct.pack_into("<HHI", out, o, 0x0000, 0xFFFF, bits)
    return bytes(out)


def dxt3_alpha(data, w, h):
    """DXT3 页 → alpha 图（每块 alpha 8 字节在前，4bit/px）。"""
    img = Image.new("L", (w, h), 0)
    px = img.load()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            o = ((by // 4) * (w // 4) + bx // 4) * 16
            bits = struct.unpack("<Q", data[o:o + 8])[0]
            for y in range(4):
                for x in range(4):
                    px[bx + x, by + y] = ((bits >> (4 * (y * 4 + x))) & 0xF) * 17
    return img


def dxt3_encode_mask(mask):
    """alpha 图 → DXT3（白块 + 4bit alpha），输出 w*h 字节。"""
    w, h = mask.size
    mb = mask.load()
    out = bytearray(w * h)
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            o = ((by // 4) * (w // 4) + bx // 4) * 16
            a = 0
            for y in range(4):
                for x in range(4):
                    v = mb[bx + x, by + y]
                    nib = min(15, (v * 15 + 127) // 255)     # 保留原版 4bit 抗锯齿
                    a |= nib << (4 * (y * 4 + x))
            struct.pack_into("<Q", out, o, a)
            struct.pack_into("<HHI", out, o + 8, 0xFFFF, 0xFFFF, 0)   # 全白
    return bytes(out)


def main():
    os.makedirs(OUT, exist_ok=True)
    chars = cjk_chars()
    print("CJK chars", len(chars))
    for font, (cw, ch, px, weight, top, adv_def, thr) in FONTS.items():
        mask = Image.new("L", (ATLAS_W, ATLAS_H), 0)
        rows = []
        cols = (ATLAS_W - PAGE_W) // cw
        for i, c in enumerate(chars):
            col, row = i % cols, i // cols
            x, y = PAGE_W + col * cw, row * ch
            if y + ch > ATLAS_H:
                print("font %s: overflow at %d (CJK area full)" % (font, i))
                break
            cell, adv = draw_cell(FONT_TTF.get(font, TTF), c, cw, ch, px, weight, top, adv_def, thr)
            mask.paste(cell, (x, y))
            rows.append("%04X\t%d\t%d\t%d\t%d\t%d" % (ord(c), x, y, cw, ch, adv))
        # DXT3 图集：左上放原版英文页（原版 Characters 坐标不变），CJK 网格写 0/255。
        # 运行期 UTexture 保持原 Format(DXT3=7) 不变，引擎按自己的 DXT3 路径创建贴图。
        orig, ow, oh = original_page(font)
        if ow > PAGE_W or oh > PAGE_H:
            raise RuntimeError("original page too big %dx%d" % (ow, oh))
        mask.paste(dxt3_alpha(orig, ow, oh), (0, 0))
        data = dxt3_encode_mask(mask)
        open(os.path.join(OUT, font + ".dxt3"), "wb").write(data)
        open(os.path.join(OUT, font + ".tsv"), "w", encoding="utf-8", newline="\n").write(
            "#cp\tx\ty\tw\th\tadv\n" + "\n".join(rows) + "\n")
        mask.save(os.path.join(OUT, font + "_preview.png"))
        print("%-14s chars=%d page=%d bytes (orig %dx%d)" % (font, len(rows), len(data), ow, oh))
    return 0


if __name__ == "__main__":
    sys.exit(main())
