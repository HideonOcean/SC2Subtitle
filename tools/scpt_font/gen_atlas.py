# -*- coding: utf-8 -*-
"""Generate SCPT ASI pre-rendered CJK font atlases.

Outputs (per px size) into tool/SCPTFontASI/data:
  atlas_<px>.bgra   2048x2048 A8R8G8B8 (BGRA byte order), white RGB + glyph alpha
  tga/page_<px>.tga 2048x2048 8-bit grayscale (TGA imageType=3)，与 bgra 的 alpha 通道一致
  metrics_<px>.txt  header then: codepoint x y w h ox oy advance

TGA 只是为了与 SCCT 补丁的 Fonts/*.tga 对齐形态、便于目视检查；
ASI 运行时仍读 bgra（同像素，省一次解析）。
"""
import glob
import os
import sys
from PIL import Image, ImageDraw, ImageFont


def _arg(name, default):
    for a in sys.argv[1:]:
        if a.startswith("--" + name + "="):
            return a.split("=", 1)[1]
    return default

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# 2026-11-26：换回思源（矢量，任意字号都锐利）。常盘殿宋 16 只在 16px 干净，
# 而引擎正文是 18px，需要 font_px=16 压尺寸，反而让整体字变小、观感更暗。
TTF = _arg("ttf", os.path.join(ROOT, "localization", "SourceHanSansSC-VF.ttf"))
# 思源 VF 的 wght 轴默认是 250(ExtraLight)，必须显式设定。
VARIATION_AXES = [400]
VARIATION_NAME = "Regular"
# 小字号加一档字重，贴近官方 14~16px 点阵字的笔画厚度（2026-11-25 实测 18px +17% 墨迹）。
WEIGHT_BY_SIZE = {}   # 统一 400（Regular）：字幕/正文都按用户要求保持思源 400 字重
TXT = _arg("txt", os.path.join(ROOT, "localization", "txt", "CHS"))
OUT = os.path.join(ROOT, "tool", "SCPTFontASI", "data")
PAGE = 2048
SIZES = (12, 14, 16, 18, 24, 28, 32, 36)
# 12/14/16/18 = 与引擎 1:1 的二值页（备用）；24/28/36 = 2 倍超采样页，保留灰度：
# 屏幕上 UI 被放大 2.5 倍，18px 源直接放大很糊，36px 源缩到 18 画布像素再放大只要 ×1.25。
BINARY_SIZES = (12, 14, 16, 18)
# 官方繁中字体是 AntiAlias=0（1-bit 实心边）。渲染完再做一次阈值二值化，
# 笔画才会像原版那样“实心、和英文一样清晰”；否则 AA 的细边看着发灰。
SOLID = True
SOLID_THRESHOLD = 128


def load_chars():
    chars = set(chr(c) for c in range(0x20, 0x7f))
    for path in glob.glob(os.path.join(TXT, "*.int")):
        raw = open(path, "rb").read()
        text = raw[2:].decode("utf-16-le") if raw[:2] == b"\xff\xfe" else raw.decode("utf-8", "ignore")
        chars.update(text)
    # remove controls/newlines
    return sorted(c for c in chars if ord(c) >= 0x20 and c not in "\r\n\t")


def main():
    os.makedirs(OUT, exist_ok=True)
    chars = load_chars()
    print("chars", len(chars))
    for px in SIZES:
        font = ImageFont.truetype(TTF, px)
        # 固定 wght=400（Regular）：VF 默认是 250(ExtraLight)，不设定会得到极细字重
        weight = WEIGHT_BY_SIZE.get(px)
        if weight:
            try:
                font.set_variation_by_axes([weight])
            except Exception as e:
                print("variation axes failed:", e)
                try:
                    font.set_variation_by_name(VARIATION_NAME)
                except Exception as e2:
                    print("variation name failed:", e2)
        try:
            print("px=%d variation=%s" % (px, font.getvariation()))
        except Exception:
            pass
        ascent, descent = font.getmetrics()
        cell = px + 8
        cols = PAGE // cell
        if cols * cols < len(chars):
            raise SystemExit(f"px={px} too many chars for {PAGE}: {cols*cols} < {len(chars)}")
        img = Image.new("L", (PAGE, PAGE), 0)
        draw = ImageDraw.Draw(img)
        lines = [f"{px} {ascent} {descent} {PAGE} {PAGE}"]
        for i, ch in enumerate(chars):
            cp = ord(ch)
            adv = font.getlength(ch)
            bbox = font.getbbox(ch)
            x0, y0, x1, y1 = bbox
            w, h = max(0, x1 - x0), max(0, y1 - y0)
            gx, gy = (i % cols) * cell, (i // cols) * cell
            if w > 0 and h > 0:
                # bbox is relative to (pen, top); place its top-left at gx,gy
                draw.text((gx - x0, gy - y0), ch, font=font, fill=255)
            lines.append(f"{cp} {gx} {gy} {w} {h} {x0} {y0} {adv:.3f}")
        if SOLID and px in BINARY_SIZES:
            img = img.point(lambda v: 255 if v >= SOLID_THRESHOLD else 0)
        # L -> RGBA (white + alpha) -> BGRA for D3DFMT_A8R8G8B8
        white = Image.new("L", (PAGE, PAGE), 255)
        rgba = Image.merge("RGBA", (white, white, white, img)).tobytes()
        bgra = bytearray(len(rgba))
        bgra[0::4] = rgba[2::4]
        bgra[1::4] = rgba[1::4]
        bgra[2::4] = rgba[0::4]
        bgra[3::4] = rgba[3::4]
        open(os.path.join(OUT, f"atlas_{px}.bgra"), "wb").write(bgra)
        tga_dir = os.path.join(OUT, "tga")
        os.makedirs(tga_dir, exist_ok=True)
        img.save(os.path.join(tga_dir, f"page_{px}.tga"))
        open(os.path.join(OUT, f"metrics_{px}.txt"), "w", encoding="ascii", newline="\n").write("\n".join(lines) + "\n")
        # 同时输出 BMFont 文本格式（与 snowb-bmf / BMFont 工具的导出同构），
        # 便于用第三方工具重新生成/比对，也便于 bmf_to_atlas.py 反向导入。
        fnt_dir = os.path.join(OUT, "bmf")
        os.makedirs(fnt_dir, exist_ok=True)
        face = os.path.splitext(os.path.basename(TTF))[0]
        with open(os.path.join(fnt_dir, f"page_{px}.fnt"), "w", encoding="utf-8", newline="\n") as fh:
            fh.write('info face="%s" size=%d bold=0 italic=0 charset="" unicode=1 stretchH=100 '
                     'smooth=0 aa=1 padding=0,0,0,0 spacing=0,0 outline=0\n' % (face, px))
            fh.write("common lineHeight=%d base=%d scaleW=%d scaleH=%d pages=1 packed=0\n"
                     % (ascent + descent, ascent, PAGE, PAGE))
            fh.write('page id=0 file="../tga/page_%d.tga"\n' % px)
            fh.write("chars count=%d\n" % len(lines[1:]))
            for ln in lines[1:]:
                cp, gx, gy, w, h, ox, oy, adv = ln.split()
                fh.write("char id=%s x=%s y=%s width=%s height=%s xoffset=%s yoffset=%s "
                         "xadvance=%s page=0 chnl=15\n" % (cp, gx, gy, w, h, ox, oy, adv))
        print(px, "glyphs", len(chars), "cell", cell, "cols", cols, "ascent/descent", ascent, descent)


if __name__ == "__main__":
    main()
