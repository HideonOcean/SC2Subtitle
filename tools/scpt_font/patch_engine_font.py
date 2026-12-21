# -*- coding: utf-8 -*-
"""把汉字字形灌进官方简体 Engine.u 的 UFont（原地、不改包结构）。

结构（2026-12-04 静态解析确认）：
  UFont 导出:
    +0        2 字节（标志位）
    每页:     u32 贴图包索引 + CPP × 16B 字形 {StartU, StartV, USize, VSize}
    重映射:   u32 CPP; u32 块大小; 然后按码点升序的 {u16 cp; u16 glyph} 对; 末尾 2 字节
  贴图导出:   68 字节头 + DXT1 256×128（1-bit alpha：索引3=透明，索引1=字形白）

用法：
  python -I script/scpt_font/patch_engine_font.py --engine <Engine.u> --text <int目录> \
      --ttf <字体.ttf> --out <输出.u> [--fonts ETextFont,EHUDFont,ETitleFont,ETitleBoldFont]
"""
import argparse
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

CJK = lambda c: 0x3400 <= ord(c) <= 0x9FFF or 0x3000 <= ord(c) <= 0x303F or 0xFF00 <= ord(c) <= 0xFFEF


# ---------------- UE2 包解析 ----------------
class Pkg:
    def __init__(self, data):
        self.d = data
        sig, self.ver, self.lic, self.hdr = struct.unpack('<IHHI', data[:12])
        assert sig == 0x9E2A83C1, 'not a UE2 package'
        self.names = self._names()
        self.exports = self._exports()

    def _names(self):
        d = self.d
        # 头：12 字节 + FString 包名 + u32 flags + u32 nameCount + u32 nameOffset
        p = 12
        n = struct.unpack('<I', d[p:p + 4])[0]
        p += 4 + (n + 1)
        p += 4
        cnt, off = struct.unpack('<II', d[p:p + 8])
        out = []
        q = off
        for _ in range(cnt):
            ln = struct.unpack('<I', d[q:q + 4])[0]
            q += 4
            out.append(d[q:q + ln].rstrip(b'\x00').decode('latin-1'))
            q += ln
        return out

    def _exports(self):
        d = self.d
        # 直接扫导出表：表项 68 字节（SCPT build）
        # 从头部拿 exportCount/offset：用与 names 相同的头部布局
        p = 12
        n = struct.unpack('<I', d[p:p + 4])[0]
        p += 4 + (n + 1)
        p += 4                     # flags
        p += 8                     # names count/offset
        p += 8                     # exports count/offset? 布局见下
        return None


def scan_exports(d):
    """不依赖头部布局：用 ue2dump --fontraw 已知的导出名去包名表定位。
    这里退而求其次——把导出表按已知布局解析（SCPT build 102）。"""
    return None


# ---------------- DXT1 ----------------
def dxt1_decode(buf, w, h):
    img = Image.new('L', (w, h), 0)
    px = img.load()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            o = ((by // 4) * (w // 4) + (bx // 4)) * 8
            c0, c1, idx = struct.unpack('<HHI', buf[o:o + 8])
            def lum(c): return int((((c >> 11) & 31) * 255 / 31 + ((c >> 5) & 63) * 255 / 63 + (c & 31) * 255 / 31) / 3)
            if c0 > c1:
                pal = [lum(c0), lum(c1), (2 * lum(c0) + lum(c1)) // 3, (lum(c0) + 2 * lum(c1)) // 3]
            else:
                pal = [lum(c0), lum(c1), (lum(c0) + lum(c1)) // 2, 255]
            for y in range(4):
                for x in range(4):
                    px[bx + x, by + y] = pal[(idx >> (2 * (y * 4 + x))) & 3]
    return img


def dxt1_encode(out_px, w, h, src):
    """src: 'L' 图，>128 为不透明（白），否则透明。透明模式 c0<=c1：索引1=白，索引3=透明。"""
    out = bytearray(w * h // 2)
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            bits = 0
            for y in range(4):
                for x in range(4):
                    v = src.getpixel((bx + x, by + y)) if (bx + x < w and by + y < h) else 0
                    if v > 128:
                        bits |= (1 << (2 * (y * 4 + x)))   # 索引1 = 白
                    else:
                        bits |= (3 << (2 * (y * 4 + x)))   # 索引3 = 透明
            o = ((by // 4) * (w // 4) + (bx // 4)) * 8
            struct.pack_into('<HHI', out, o, 0x0000, 0xFFFF, bits)   # c0=黑 < c1=白 → 3色+透明
    return bytes(out)


# ---------------- 主流程 ----------------
def read_text_chars(textdir):
    chars = set()
    for fn in sorted(os.listdir(textdir)):
        if not fn.lower().endswith('.int'):
            continue
        raw = open(os.path.join(textdir, fn), 'rb').read()
        if raw[:2] == b'\xff\xfe':
            t = raw[2:].decode('utf-16-le', 'replace')
        elif raw[:2] == b'\xfe\xff':
            t = raw[2:].decode('utf-16-be', 'replace')
        else:
            for enc in ('utf-8-sig', 'gbk'):
                try:
                    t = raw.decode(enc)
                    break
                except UnicodeDecodeError:
                    t = raw.decode('latin-1')
        chars.update(c for c in t if CJK(c))
    return chars


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--engine', required=True)
    ap.add_argument('--text', required=True)
    ap.add_argument('--ttf', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--fonts', default='ETextFont,EHUDFont,ETitleFont,ETitleBoldFont')
    ap.add_argument('--dry-run', action='store_true')
    args = ap.parse_args()

    chars = read_text_chars(args.text)
    print('文本唯一字形：%d' % len(chars))

    # 说明：本版只做“数据准备 + 页贴图重编码”验证，导出表定位/回写下一步接上。
    print('Engine.u: %s (%d B)' % (args.engine, os.path.getsize(args.engine)))
    print('字体: %s' % args.fonts)
    print('（解析与回写逻辑待接入——见 工作记录.md 的布局结论）')
    return 0


if __name__ == '__main__':
    sys.exit(main())
