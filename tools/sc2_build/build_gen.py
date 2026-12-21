# -*- coding: utf-8 -*-
"""生成 General（GEN）文本基底：英文基底 + WSF 兼容键 + 官方繁转简 NPC speech 补齐 + Whisper 音频文本回填。

规则：
  1. 以 localization/txt/ENG/*.int（官方英文）为基底（文件、键序、英文值、UTF-16LE+BOM）。
  2. WSF 兼容：从 package/ref/wsf/ENG 合并 WSF 新增键（CHECKPOINT/CHECKPOINTNAME，保持英文）。
  3. 补齐官方繁转简的 NPC 非剧情对白 speech：
     官方 CHT 关卡 .int 中存在、但 ENG 中缺失的 Speech_* 键（11 个），
     用项目同一 OpenCC t2s + 固定字形规整（prepare_text.to_chs）转简后插入 GEN 对应段末。
  4. Whisper 音频文本回填（可选，--whisper-out 存在时）：
     - temp/voices/speech_manifest.tsv 是 Speech 调用 -> 音频文件（<包>.<段>.<键>.wav 等）的索引；
     - GEN/audio_text/<File>.int：结构与主 GEN 相同，所有 CHT Speech 键的值改为 Whisper 英文转写
       （无转写则保留原值）；
     - GEN/speech_audio_text.tsv：按 key 列出 audio、官方英/简中文本、Whisper 文本；
     - 主 GEN/*.int 仅回填“值仍为空”的 speech 键（不覆盖官方英文/已补齐的官方简中）。

产物：
  localization/txt/GEN/*.int                 主 GEN 文本（UTF-16LE+BOM）
  localization/txt/GEN/audio_text/*.int      Whisper 音频转写回填层（有 Whisper 输出时）
  localization/txt/GEN/speech_audio_text.tsv  按 key 的音频/文本/转写索引
  localization/txt/GEN/README.txt            说明
  temp/gen_report.txt                        生成报告
"""
import argparse
import collections
import os
import shutil
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
from int_io import read_int, write_int  # noqa: E402
from prepare_text import to_chs, read_wsf, merge_wsf_only  # noqa: E402

ENG_DIR = os.path.join(ROOT, "localization", "txt", "ENG")
CHT_DIR = os.path.join(ROOT, "localization", "txt", "CHT")
CHS_DIR = os.path.join(ROOT, "localization", "txt", "CHS")
GEN_DIR = os.path.join(ROOT, "localization", "txt", "GEN")
AUDIO_TEXT_DIR = os.path.join(GEN_DIR, "audio_text")
CATALOG = os.path.join(ROOT, "tool", "SCPTFontASI", "data", "Subtitle_speech.txt")
SPEECH_MANIFEST = os.path.join(ROOT, "temp", "voices", "speech_manifest.tsv")
WHISPER_OUT_DEFAULT = os.path.join(ROOT, "temp", "whisper_out")
REPORT = os.path.join(ROOT, "temp", "gen_report.txt")


def load_speech_manifest():
    rows = []
    if not os.path.isfile(SPEECH_MANIFEST):
        return rows
    for ln in open(SPEECH_MANIFEST, encoding="utf-8"):
        if ln.startswith("#") or not ln.strip():
            continue
        p = ln.rstrip("\n").split("\t")
        if len(p) < 9:
            continue
        rows.append({
            "audio": p[0], "package": p[1], "section": p[2], "key": p[3], "sound": p[4],
            "wav": p[5], "csb": p[6], "uc": p[7], "text": p[8],
            "collision": p[9] if len(p) > 9 else "0",
        })
    return rows


def load_catalog_keys():
    """Subtitle_speech.txt 的 (PackageFile.lower, Section, Key) 集合（NPC 非剧情对白）"""
    out = set()
    if not os.path.isfile(CATALOG):
        return out
    for ln in open(CATALOG, encoding="utf-8"):
        if ln.startswith("#") or not ln.strip():
            continue
        p = ln.rstrip("\n").split("\t")
        if len(p) < 5:
            continue
        pkg = p[4].replace("\\\\", "\\").split("\\")[-1]
        out.add((pkg.lower(), p[2], p[3]))
    return out


def read_whisper_texts(whisper_dir, manifest):
    """读取 Whisper .text 输出，按 manifest 的 audio_file 名（去 .wav 加 .text）取转写。"""
    out = {}
    if not whisper_dir or not os.path.isdir(whisper_dir):
        return out
    for r in manifest:
        a = r["audio"]
        if not a or a == "-":
            continue
        stem = os.path.splitext(a)[0]
        p = os.path.join(whisper_dir, stem + ".text")
        if not os.path.isfile(p):
            continue
        lines = []
        for ln in open(p, encoding="utf-8", errors="ignore"):
            s = ln.strip()
            if s:
                lines.append(s)
        txt = " ".join(lines)
        txt = " ".join(txt.split())
        if txt:
            out[(r["package"].lower(), r["section"], r["key"])] = txt
    return out


def insert_missing_keys(rows, additions):
    """rows: [(section,key,value,en)]；additions: [(section,key,value,en)] 按段末插入。"""
    out = list(rows)
    for s, k, v, en in additions:
        # 找同段最后一行；无此段则追加到末尾
        pos = -1
        for i, r in enumerate(out):
            if r[0] == s:
                pos = i
        if pos >= 0:
            out.insert(pos + 1, (s, k, v, en))
        else:
            out.append((s, k, v, en))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--whisper-out", default=WHISPER_OUT_DEFAULT)
    ap.add_argument("--no-whisper", action="store_true")
    args = ap.parse_args()

    os.makedirs(GEN_DIR, exist_ok=True)
    if os.path.isdir(AUDIO_TEXT_DIR):
        shutil.rmtree(AUDIO_TEXT_DIR)
    os.makedirs(AUDIO_TEXT_DIR, exist_ok=True)

    manifest = load_speech_manifest()
    catalog_keys = load_catalog_keys()
    whisper = {} if args.no_whisper else read_whisper_texts(args.whisper_out, manifest)

    # speech key -> manifest row / audio / whisper
    speech_by_key = {}
    for r in manifest:
        speech_by_key[(r["package"].lower(), r["section"], r["key"])] = r

    report = []
    report.append("GEN build report")
    report.append("whisper texts loaded: %d" % len(whisper))
    report.append("speech manifest rows: %d; catalog keys: %d" % (len(manifest), len(catalog_keys)))

    extra_keys_all = []
    whisper_filled = 0
    total_files = 0
    for name in sorted(os.listdir(ENG_DIR)):
        if not name.lower().endswith(".int"):
            continue
        total_files += 1
        base_name = name[:-4]
        fil_key = base_name.lower()
        en_rows = read_int(os.path.join(ENG_DIR, name))[0]
        cht_rows = read_int(os.path.join(CHT_DIR, name))[0] if os.path.isfile(os.path.join(CHT_DIR, name)) else []
        cht_map = {(s, k): v for s, k, v in cht_rows}
        en_keys = {(s, k) for s, k, v in en_rows}

        # 1) 英文基底（rows: section,key,value,english）
        rows = [(s, k, v, v) for s, k, v in en_rows]

        # 2) 官方繁转简补齐：CHT 有、ENG 没有的 Speech_* 键
        additions = []
        for s, k, v in cht_rows:
            if (s, k) not in en_keys and k.startswith("Speech_") and v.strip():
                tv = to_chs(v)
                additions.append((s, k, tv, v))
                extra_keys_all.append((name, s, k, tv))
        rows = insert_missing_keys(rows, additions)

        # 3) WSF 兼容新增键（英文原值）
        rows, wsf_added = merge_wsf_only(rows, read_wsf(name))

        # 4) 主 GEN 的 NPC 非剧情 speech 键按 key 回填 Whisper 音频文本：
        #    - 官方繁中新增、英文缺失并由上一步补齐的键：保留官方繁转简译文；
        #    - 其余 NPC speech 键（speech_catalog 命中）：值改为 Whisper 音频转写；
        #    - 仍为空的 speech 键也尝试用 Whisper 补齐。
        cht_only_added = {(s, k) for s, k, v, en in additions}
        for i, (s, k, v, en) in enumerate(rows):
            if (s, k) in cht_only_added:
                continue
            w = whisper.get((fil_key, s, k), "")
            if not w:
                continue
            if (fil_key, s, k) in catalog_keys or not v.strip():
                rows[i] = (s, k, w, en)
                whisper_filled += 1

        # 4b) 补入 CHT 也缺行的 Speech 调用键（如 P412_SadonoClone Speech_0001L..4L）：
        #     有 Whisper 转写则填转写，否则补空键占位（GEN 键集合覆盖全部 Speech 调用）
        row_keys = {(s, k) for s, k, v, en in rows}
        missing_add = []
        for r in manifest:
            if r["package"].lower() != fil_key or r["audio"] == "-":
                continue
            k2 = (r["section"], r["key"])
            if k2 in row_keys:
                continue
            w = whisper.get((fil_key, r["section"], r["key"]), "")
            missing_add.append((r["section"], r["key"], w, ""))
            row_keys.add(k2)
        if missing_add:
            rows = insert_missing_keys(rows, missing_add)
            for s, k, w, en in missing_add:
                report.append("  speech key missing in ENG/CHT: %s.%s.%s whisper=%r" % (base_name, s, k, w))

        write_int(os.path.join(GEN_DIR, name), [(s, k, v) for s, k, v, _ in rows])

        # 5) audio_text 层：所有 CHT Speech 键回填 Whisper 转写（无转写保留主值）
        audio_rows = []
        for s, k, v, en in rows:
            w = whisper.get((fil_key, s, k), "")
            if w and (fil_key, s, k) in speech_by_key:
                audio_rows.append((s, k, w))
            else:
                audio_rows.append((s, k, v))
        write_int(os.path.join(AUDIO_TEXT_DIR, name), audio_rows)

        report.append("%-28s rows=%-4d wsf_added=%d cht_speech_added=%d audio_text_keys=%d"
                      % (name, len(rows), len(wsf_added), len(additions),
                         sum(1 for s, k, v, en in rows if (fil_key, s, k) in speech_by_key)))

    # 6) 按 key 的音频/文本/转写索引
    chs = {}
    for fn in os.listdir(CHS_DIR):
        if fn.lower().endswith(".int"):
            chs[fn[:-4].lower()] = {(s, k): v for s, k, v in read_int(os.path.join(CHS_DIR, fn))[0]}
    cht_all = {}
    for fn in os.listdir(CHT_DIR):
        if fn.lower().endswith(".int"):
            cht_all[fn[:-4].lower()] = {(s, k): v for s, k, v in read_int(os.path.join(CHT_DIR, fn))[0]}
    eng_all = {}
    for fn in os.listdir(ENG_DIR):
        if fn.lower().endswith(".int"):
            eng_all[fn[:-4].lower()] = {(s, k): v for s, k, v in read_int(os.path.join(ENG_DIR, fn))[0]}

    tsv_rows = []
    for r in manifest:
        fk = r["package"].lower()
        k3 = (fk, r["section"], r["key"])
        w = whisper.get(k3, "")
        en = eng_all.get(fk, {}).get((r["section"], r["key"]), "")
        ch = chs.get(fk, {}).get((r["section"], r["key"]), "")
        if not ch:
            cv = cht_all.get(fk, {}).get((r["section"], r["key"]), "")
            if cv:
                ch = to_chs(cv)
        tsv_rows.append((r["audio"], r["package"], r["section"], r["key"], r["sound"],
                         "1" if k3 in catalog_keys else "0", en, ch, w,
                         "1" if r["collision"] == "1" else "0"))
    with open(os.path.join(GEN_DIR, "speech_audio_text.tsv"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# audio_file\tpackage_file\tsection\tkey\tsound\tin_catalog\tofficial_en\tofficial_chs\twhisper_text\tcollision\n")
        for r in tsv_rows:
            f.write("\t".join(str(x).replace("\t", " ").replace("\n", "\\n").replace("\r", "") for x in r) + "\n")

    with open(os.path.join(GEN_DIR, "README.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write("General (GEN) 文本目录\n")
        f.write("=======================\n")
        f.write("1) *.int：以官方英文 ENG 为基底（键序/英文值），合并 WSF 新增兼容键（保持英文），\n")
        f.write("   并补齐官方繁中有、英文没有的 Speech_* 行（NPC 非剧情对白，官方繁转简）。\n")
        f.write("2) audio_text/*.int：同结构；对 CHT Speech 键回填 Whisper (Purfview Faster Whisper XXL,\n")
        f.write("   distil-large-v3.5) 由音频生成的英文文本；无转写时保留主值。\n")
        f.write("3) speech_audio_text.tsv：按 (Package,Section,Key) 的音频文件/官方英文/官方简中/Whisper 文本索引。\n")
        f.write("音频命名见 temp/voices/speech_manifest.tsv：同 (文件,键) 唯一时 <File>.<Key>.wav，\n")
        f.write("冲突时 <File>.<Section>.<Key>.wav。\n")

    report.append("")
    report.append("CHT-only speech keys inserted into main GEN: %d" % len(extra_keys_all))
    for x in extra_keys_all:
        report.append("  %s [%s].%s = %s" % x)
    report.append("Whisper texts: %d; main GEN empty values filled: %d; audio_text index rows: %d"
                  % (len(whisper), whisper_filled, len(tsv_rows)))
    with open(REPORT, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(report) + "\n")
    print("\n".join(report[:6]))
    print("GEN ->", GEN_DIR)


if __name__ == "__main__":
    main()
