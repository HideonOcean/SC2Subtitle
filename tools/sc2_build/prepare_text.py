# -*- coding: utf-8 -*-
"""以官方英文 .int 为基底重建 CHS 文本与编辑 CSV。

规则（用户指定，2026-12-17 定）：
  - 键集合/顺序 = 官方英文 int（另补官方繁中特意添加、英文缺行的 NPC 非剧情对白 Speech_* 键）；
  - 译文只从**官方繁体**同键取样：OpenCC t2s + 固定字形规整；
  - 官方繁中没有该键（或值为空）→ 保留官方英文原文；
  - 官方繁中有、英文没有的 Speech_* 键 → 按官方繁转简补入（与 GEN 生成规则一致）；
  - WSF 新增键（官英/官繁都没有）不翻译，以英文原值并入基底，仅用于宽屏补丁兼容；
  - 不读取既有 CHS，避免把历史人工改动/WSF 覆盖层当作译文来源。

字形规整（与既有 CHS 一致，可复现）：
  妳→你、牠→它、於→于、﹝ ﹞→[ ]、拉奜克→拉斐克。

产物：
  localization/txt/ENG/<File>.int        官方英文基底（不存在时复制）
  localization/txt/CHS/<File>.int        简中（官英键序 + WSF 兼容键）
  localization/csv/CHS/<File>.csv        [Section].Key,English,中文

用法：python -I script/sc2_build/prepare_text.py
"""
import os
import sys

import opencc

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
from int_io import read_int, write_int, write_csv  # noqa: E402
from cht2chs import clean_span  # noqa: E402

EN_DIR = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow", "system", "Localization", "English")
CHT_DIR = os.path.join(ROOT, "localization", "txt", "CHT")
WSF_DIR = os.path.join(ROOT, "package", "ref", "wsf", "ENG")
ENG_OUT = os.path.join(ROOT, "localization", "txt", "ENG")
CHS_DIR = os.path.join(ROOT, "localization", "txt", "CHS")
CSV_DIR = os.path.join(ROOT, "localization", "csv", "CHS")

# 官繁→简中的固定字形规整（不是机器改写，只处理 t2s 遗留的异体/标点）
NORMALIZE = (
    ("妳", "你"),
    ("牠", "它"),
    ("於", "于"),
    ("﹝", "["),
    ("﹞", "]"),
    ("拉奜克", "拉斐克"),
)

CC = opencc.OpenCC("t2s")


def to_chs(value):
    text = clean_span(CC.convert(value))[0]
    for old, new in NORMALIZE:
        text = text.replace(old, new)
    return text


def load_map(path):
    rows, _ = read_int(path)
    return {(s, k): v for s, k, v in rows}


def read_wsf(name):
    path = os.path.join(WSF_DIR, name)
    if not os.path.isfile(path):
        return []
    return read_int(path)[0]


def merge_wsf_only(base_rows, wsf_rows):
    """把 WSF 新增键按 WSF 中的相对位置并入基底；值保持英文。

    base_rows: [(section, key, value, english)]
    wsf_rows:  [(section, key, wsf_value)]
    """
    out = list(base_rows)
    base_keys = {(s, k) for s, k, _, _ in out}
    added = set()
    anchor = None
    for s, k, v in wsf_rows:
        if (s, k) in base_keys:
            for i, (bs, bk, _, _) in enumerate(out):
                if bs == s and bk == k:
                    anchor = i
            continue
        if (s, k) in added:
            continue
        row = (s, k, v, v)
        if anchor is not None and out[anchor][0] == s:
            out.insert(anchor + 1, row)
            anchor += 1
        else:
            pos = [i for i, (bs, _, _, _) in enumerate(out) if bs == s]
            at = pos[-1] + 1 if pos else len(out)
            out.insert(at, row)
            anchor = at
        added.add((s, k))
    return out, added


def main():
    if not os.path.isdir(CHT_DIR):
        sys.exit("找不到官方繁中目录：" + CHT_DIR)
    os.makedirs(ENG_OUT, exist_ok=True)
    os.makedirs(CSV_DIR, exist_ok=True)
    for name in sorted(os.listdir(EN_DIR)):
        if not name.lower().endswith(".int"):
            continue
        en_rows, _ = read_int(os.path.join(EN_DIR, name))
        # 每次都从官方英文重建参考副本，避免历史 WSF/人工改动残留
        write_int(os.path.join(ENG_OUT, name), en_rows)

        cht_path = os.path.join(CHT_DIR, name)
        cht_rows = read_int(cht_path)[0] if os.path.isfile(cht_path) else []
        cht_map = {(s0, k0): v0 for s0, k0, v0 in cht_rows}

        rows = []
        have = set()
        for s, k, v in en_rows:
            cht_v = cht_map.get((s, k), "")
            tv = to_chs(cht_v) if cht_v.strip() else v
            if not tv.strip():
                tv = v
            rows.append((s, k, tv, v))
            have.add((s, k))

        # 官方繁中特意添加、英文基底没有对应行的 NPC 非剧情对白 Speech_* 键：
        # 用官方繁中同键转简补齐（GEN 同规则；保证关卡 Localize 能取到文本）
        cht_added = 0
        for s, k, v in cht_rows:
            if (s, k) in have or not k.startswith("Speech_") or not v.strip():
                continue
            tv = to_chs(v)
            pos = -1
            for i, r in enumerate(rows):
                if r[0] == s:
                    pos = i
            if pos >= 0:
                rows.insert(pos + 1, (s, k, tv, ""))
            else:
                rows.append((s, k, tv, ""))
            have.add((s, k))
            cht_added += 1

        rows, added = merge_wsf_only(rows, read_wsf(name))

        write_int(os.path.join(CHS_DIR, name), [(s, k, tv) for s, k, tv, _ in rows])
        write_csv(os.path.join(CSV_DIR, os.path.splitext(name)[0] + ".csv"),
                  [("[%s].%s" % (s, k), en, tv) for s, k, tv, en in rows])
        print("%-28s keys=%-5d wsf_keys=%d cht_speech=%d" % (name, len(rows), len(added), cht_added))
    print("done ->", CSV_DIR)


if __name__ == "__main__":
    main()
