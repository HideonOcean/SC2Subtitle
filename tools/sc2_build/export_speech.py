# -*- coding: utf-8 -*-
"""重新提取官方繁中 Speech 对白音频（含 NPC 非剧情对白），按关卡文件+键命名。

命名规则（用户指定格式 [文件名.Speech_***].wav）：
  文件名 = 关卡 .int 文件基名（如 P_4_3_2_TV）
  键     = Speech_00NNL（如 Speech_0002L）
  · 同一 (文件, 键) 在 .int 中只出现一次 → P_4_3_2_TV.Speech_0002L.wav
  · 同一 (文件, 键) 在多个段重复（不同段/音频不同）→ 加段名消歧：
        P_4_3_2_TV.<Section>.<Key>.wav
    否则会互相覆盖（例如 P_4_3_2_TV.Speech_0002L 在多个段里各有不同文本/音频）。

文本来源（仅用于 manifest）：
  优先 localization/txt/CHS 同键；缺失时用 localization/txt/CHT 经 OpenCC t2s+规整补齐。

音频来源：
  data/sound_map_csb.txt（事件名 -> wav 文件 -> 源 .csb）→ 游戏 data/Sounds 下 wav。

产物：
  temp/voices/<name>.wav                  speech 音频（按新命名，与 talk 数字 ID 音频同目录）
  temp/voices/speech_manifest.tsv         audio / package / section / key / sound / ...
  temp/voices/speech_collisions.tsv       同名 (File,Key) 冲突组与消歧说明
"""
import collections
import os
import re
import shutil
import sys

import opencc

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
from int_io import read_int  # noqa: E402
from cht2chs import clean_span  # noqa: E402

UC_ROOT = os.path.join(ROOT, "temp", "uc_cht")
CHS_DIR = os.path.join(ROOT, "localization", "txt", "CHS")
CHT_DIR = os.path.join(ROOT, "localization", "txt", "CHT")
SOUND_MAP = os.path.join(ROOT, "data", "sound_map_csb.txt")
GAME_SOUNDS = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\data\Sounds"
OUT_VOICES = os.path.join(ROOT, "temp", "voices")
OUT_MANIFEST = os.path.join(OUT_VOICES, "speech_manifest.tsv")
OUT_COLL = os.path.join(OUT_VOICES, "speech_collisions.tsv")

SPEECH_RE = re.compile(
    r'Speech\(\s*Localize\(\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*\)\s*,'
    r'\s*(?:None|Sound\'([^\']+)\')', re.S)

NORMALIZE = (("妳", "你"), ("牠", "它"), ("於", "于"), ("﹝", "["), ("﹞", "]"), ("拉奜克", "拉斐克"))
CC = opencc.OpenCC("t2s")


def to_chs(v):
    s = clean_span(CC.convert(v))[0]
    for a, b in NORMALIZE:
        s = s.replace(a, b)
    return s


def strip_comments(text):
    out = []
    for ln in text.splitlines():
        inq = False
        q = ""
        cut = len(ln)
        for i, ch in enumerate(ln):
            if ch in ('"', "'"):
                if not inq:
                    inq = True
                    q = ch
                elif q == ch:
                    inq = False
            elif not inq and ch == "/" and i + 1 < len(ln) and ln[i + 1] == "/":
                cut = i
                break
        out.append(ln[:cut])
    return "\n".join(out)


def load_int_dir(d):
    out = {}
    for fn in sorted(os.listdir(d)):
        if fn.lower().endswith(".int"):
            out[fn[:-4].lower()] = {(s, k): v for s, k, v in read_int(os.path.join(d, fn))[0]}
    return out


def load_sound_map():
    m = {}
    for line in open(SOUND_MAP, encoding="utf-8", errors="ignore"):
        p = line.rstrip("\n").split("\t")
        if len(p) >= 2 and p[0] and p[0] not in m:
            wavs = [x.strip() for x in p[1].split(";") if x.strip()]
            m[p[0]] = (wavs, p[2] if len(p) > 2 else "")
    return m


def index_wavs(root):
    idx = {}
    for dp, _, fs in os.walk(root):
        prio = 0 if os.path.normpath(dp) == os.path.normpath(os.path.join(root, "ENGLISH")) else 1
        for fn in fs:
            if fn.lower().endswith(".wav"):
                k = fn.lower()
                if k not in idx or prio < idx[k][0]:
                    idx[k] = (prio, os.path.join(dp, fn))
    return idx


def pkg_base(pkg):
    return pkg.replace("\\\\", "\\").replace("/", "\\").split("\\")[-1]


def main():
    chs = load_int_dir(CHS_DIR)
    cht = load_int_dir(CHT_DIR)
    sound_map = load_sound_map()
    wav_index = index_wavs(GAME_SOUNDS) if os.path.isdir(GAME_SOUNDS) else {}
    os.makedirs(OUT_VOICES, exist_ok=True)

    calls = []
    uc_paths = []
    for dp, dirs, fs in os.walk(UC_ROOT):
        dirs.sort()
        for fn in sorted(fs):
            if fn.lower().endswith(".uc"):
                uc_paths.append(os.path.join(dp, fn))
    for path in sorted(uc_paths):
        rel = os.path.relpath(path, ROOT).replace("\\", "/")
        text = strip_comments(open(path, encoding="utf-8", errors="ignore").read())
        for m in SPEECH_RE.finditer(text):
            sec, key, pkg, snd = m.groups()
            fil = pkg_base(pkg)
            sound = (snd or "").split(".")[-1]
            line = text.count("\n", 0, m.start()) + 1
            calls.append((fil, sec, key, sound, rel, line))

    # 唯一三元组 (PackageFile, Section, Key)
    by_triple = collections.OrderedDict()
    for rec in calls:
        k = (rec[0], rec[1], rec[2])
        if k not in by_triple:
            by_triple[k] = rec

    pair_count = collections.Counter((r[0], r[2]) for r in by_triple.values())
    coll_groups = collections.defaultdict(list)
    for (fil, sec, key), r in by_triple.items():
        if pair_count[(fil, key)] > 1:
            coll_groups[(fil, key)].append(sec)

    # 清理旧的 Play_*.wav（旧声音名命名）；talk 数字 ID 由 export_voices.py 刷新
    for fn in os.listdir(OUT_VOICES):
        if fn.startswith("Play_") and fn.lower().endswith(".wav"):
            os.remove(os.path.join(OUT_VOICES, fn))

    rows = []
    ok = miss_map = miss_wav = miss_text = 0
    for (fil, sec, key), rec in sorted(by_triple.items()):
        _, _, _, sound, rel, line = rec
        lookup_fil = fil.lower()
        v = chs.get(lookup_fil, {}).get((sec, key), "")
        if not v.strip():
            cv = cht.get(lookup_fil, {}).get((sec, key), "")
            if cv.strip():
                v = to_chs(cv)
        if not v.strip():
            miss_text += 1
        info = sound_map.get(sound)
        if not info:
            miss_map += 1
            rows.append(("-", fil, sec, key, sound, "-", "-", rel, v, "1" if pair_count[(fil, key)] > 1 else "0"))
            continue
        wavs, csb = info
        src = None
        wavname = "-"
        for w in wavs:
            ent = wav_index.get(w.lower())
            if ent:
                src = ent[1]
                wavname = w
                break
        if not src:
            miss_wav += 1
            rows.append(("-", fil, sec, key, sound, "-", csb, rel, v, "1" if pair_count[(fil, key)] > 1 else "0"))
            continue
        if pair_count[(fil, key)] == 1:
            outname = "%s.%s.wav" % (fil, key)
        else:
            outname = "%s.%s.%s.wav" % (fil, sec, key)
        dst = os.path.join(OUT_VOICES, outname)
        if not os.path.isfile(dst) or os.path.getsize(dst) != os.path.getsize(src):
            shutil.copy2(src, dst)
        ok += 1
        rows.append((outname, fil, sec, key, sound, wavname, csb, rel, v, "1" if pair_count[(fil, key)] > 1 else "0"))

    # 用户示例 P_4_3_2_TV.Speech_0002L（文本“声音，速度...开拍！…”）对应
    # P432_sadonomovement 段；该 (文件,键) 在 .int 中有多个段同名（见 speech_collisions.tsv），
    # 这里额外生成示例短名别名，方便按 [文件名.Speech_***].wav 直接查找。
    ex_alias = ("P_4_3_2_TV.Speech_0002L.wav", "P_4_3_2_TV.P432_sadonomovement.Speech_0002L.wav")
    ex_src = os.path.join(OUT_VOICES, ex_alias[1])
    ex_dst = os.path.join(OUT_VOICES, ex_alias[0])
    if os.path.isfile(ex_src):
        if os.path.exists(ex_dst):
            os.remove(ex_dst)
        try:
            os.link(ex_src, ex_dst)
        except OSError:
            shutil.copy2(ex_src, ex_dst)

    with open(OUT_MANIFEST, "w", encoding="utf-8", newline="\n") as f:
        f.write("# audio_file\tpackage_file\tsection\tkey\tsound\tsource_wav\tsource_csb\tuc_file\ttext\tcollision\n")
        for r in rows:
            f.write("\t".join(str(x).replace("\t", " ").replace("\n", "\\n").replace("\r", "") for x in r) + "\n")
    with open(OUT_COLL, "w", encoding="utf-8", newline="\n") as f:
        f.write("# package_file\tkey\tcount\tsections\n")
        for (fil, key), secs in sorted(coll_groups.items()):
            f.write("%s\t%s\t%d\t%s\n" % (fil, key, len(secs), " | ".join(secs)))

    print("speech audio: triples=%d ok=%d miss_map=%d miss_wav=%d miss_text=%d collisions=%d"
          % (len(by_triple), ok, miss_map, miss_wav, miss_text, len(coll_groups)))
    print("  out ->", OUT_VOICES)
    print("  manifest ->", OUT_MANIFEST)


if __name__ == "__main__":
    main()
