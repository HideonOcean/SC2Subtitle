# -*- coding: utf-8 -*-
"""生成 speech 字幕目录（只存关卡文本键，不存文本）。

设计（ASI v1.2.0）：
  SC2 英文脚本里的 AEPattern::Talk(Sound'...') 对白，在官方繁中脚本中大多被改成
  Speech(Localize("Section","Key","Localization\\Pkg"), Sound'...')，文本存放在
  关卡 .int（Localization 包）中。本脚本比较官方英文 temp/uc 的 Talk 调用与官方
  繁中 temp/uc_cht 的 Speech 调用，输出：

    tool/SCPTFontASI/data/Subtitle_speech.txt
      Class <TAB> SoundShort <TAB> Section <TAB> Key <TAB> Package

  ASI 运行时按 (UObject 类名, 声音短名) 查目录，再调用 Core.dll 的 Localize()
  直接取样当前语言（简中覆盖层）关卡文本；不再使用 Subtitles.txt 里的固定文本，
  从而解决同一声音名在不同关卡/上下文有不同文本的问题。

产物：
  tool/SCPTFontASI/data/Subtitle_speech.txt   运行期目录（UTF-8，LF）
  temp/speech_catalog_report.tsv             核对报告（含离线解析出的简中文本样本）
"""
import collections
import os
import re
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
from int_io import read_int  # noqa: E402
from cht2chs import clean_span  # noqa: E402
import opencc  # noqa: E402

EN_UC = os.path.join(ROOT, "temp", "uc")
CHT_UC = os.path.join(ROOT, "temp", "uc_cht")
CHS_DIR = os.path.join(ROOT, "localization", "txt", "CHS")
CHT_DIR = os.path.join(ROOT, "localization", "txt", "CHT")
OUT = os.path.join(ROOT, "tool", "SCPTFontASI", "data", "Subtitle_speech.txt")
REPORT = os.path.join(ROOT, "temp", "speech_catalog_report.tsv")

SPEECH_RE = re.compile(
    r'Speech\(\s*Localize\(\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*\)\s*,\s*'
    r'(?:None|Sound\'([^\']+)\')', re.S)
TALK_RE = re.compile(r'(?<![A-Za-z_])Talk\(\s*(?:None|Sound\'([^\']+)\')', re.I)


def strip_comments(text):
    """去掉 // 行注释（不破坏字符串）。反编译源码每行一个语句，足够。"""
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


def walk_uc(root):
    paths = []
    for dp, dirs, fs in os.walk(root):
        dirs.sort()
        for fn in sorted(fs):
            if fn.lower().endswith(".uc"):
                paths.append(os.path.join(dp, fn))
    return sorted(paths)


def parse_talk(root):
    rows = []
    for path in walk_uc(root):
        cls = os.path.basename(path)[:-3]
        text = strip_comments(open(path, encoding="utf-8", errors="ignore").read())
        for m in TALK_RE.finditer(text):
            full = m.group(1) or ""
            short = full.split(".")[-1]
            line = text.count("\n", 0, m.start()) + 1
            rows.append((cls, short, os.path.relpath(path, ROOT).replace("\\", "/"), line))
    return rows


def parse_speech(root):
    rows = []
    for path in walk_uc(root):
        cls = os.path.basename(path)[:-3]
        text = strip_comments(open(path, encoding="utf-8", errors="ignore").read())
        for m in SPEECH_RE.finditer(text):
            sec, key, pkg, full = m.groups()
            line = text.count("\n", 0, m.start()) + 1
            rows.append({
                "cls": cls, "sec": sec, "key": key, "pkg": pkg,
                "sound": (full or "").split(".")[-1],
                "file": os.path.relpath(path, ROOT).replace("\\", "/"), "line": line,
            })
    return rows


NORMALIZE = (("妳", "你"), ("牠", "它"), ("於", "于"), ("﹝", "["), ("﹞", "]"), ("拉奜克", "拉斐克"))
CC = opencc.OpenCC("t2s")


def to_chs(v):
    text = clean_span(CC.convert(v))[0]
    for old, new in NORMALIZE:
        text = text.replace(old, new)
    return text


def load_int_dir(d):
    ints = {}
    for fn in sorted(os.listdir(d)):
        if fn.lower().endswith(".int"):
            ints[fn[:-4].lower()] = {
                (s, k): v for s, k, v in read_int(os.path.join(d, fn))[0]
            }
    return ints


def pkg_file(pkg):
    return pkg.replace("\\\\", "\\").replace("/", "\\").split("\\")[-1].lower()


def lookup_text(ints, cht_ints, pkg, sec, key):
    f = pkg_file(pkg)
    d = ints.get(f, {})
    v = ""
    if (sec, key) in d:
        v = d[(sec, key)]
    else:
        sl, kl = sec.lower(), key.lower()
        for (s, k), val in d.items():
            if s.lower() == sl and k.lower() == kl:
                v = val
                break
    if v.strip():
        return v
    # 英文基底缺行、CHS 未补：用官方繁中 t2s 作为目录校验文本（运行期仍由关卡 CHS/GEN 文本为准）
    dc = cht_ints.get(f, {})
    cv = dc.get((sec, key), "")
    if not cv:
        sl, kl = sec.lower(), key.lower()
        for (s, k), val in dc.items():
            if s.lower() == sl and k.lower() == kl:
                cv = val
                break
    return to_chs(cv) if cv.strip() else ""


def main():
    en_talk = parse_talk(EN_UC)
    cht_speech = parse_speech(CHT_UC)
    ints = load_int_dir(CHS_DIR)
    cht_ints = load_int_dir(CHT_DIR)

    # EN Talk 调用按 (class, sound) 分组；None 声音不在目录内
    en_groups = collections.OrderedDict()
    for cls, short, rel, line in en_talk:
        if not short:
            continue
        k = (cls.lower(), short.lower())
        en_groups.setdefault(k, []).append((cls, short, rel, line))

    # CHT Speech(Localize(...), Sound) 按 (class, sound) 收集候选键（保持脚本行序）
    cht_groups = collections.defaultdict(list)
    for r in cht_speech:
        if not r["sound"]:
            continue
        k = (r["cls"].lower(), r["sound"].lower())
        ident = (r["sec"], r["key"], r["pkg"])
        if ident not in [x[0] for x in cht_groups[k]]:
            cht_groups[k].append((ident, r))

    entries = []
    no_match = []
    empty_all = []
    report = []
    for k, rows in sorted(en_groups.items()):
        cands = cht_groups.get(k, [])
        if not cands:
            no_match.append((k, rows[0]))
            continue
        texts = []
        for (sec, key, pkg), r in cands:
            texts.append((sec, key, pkg, lookup_text(ints, cht_ints, pkg, sec, key)))
        if not any(t[3].strip() for t in texts):
            empty_all.append((k, texts))
            continue
        for sec, key, pkg, _ in texts:
            entries.append((rows[0][0], rows[0][1], sec, key, pkg.replace("\\\\", "\\")))
        report.append("%s\t%s\t%s\t%s" % (
            rows[0][0], rows[0][1],
            "|".join("%s:%s%s" % (t[0], t[1], "" if t[3].strip() else "(empty)") for t in texts),
            "|".join(t[3].replace("\t", " ").replace("\r", " ").replace("\n", "\\n") for t in texts if t[3].strip())))

    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("# SC2Subtitle speech catalog（关卡文本键目录，不含译文）\n")
        f.write("# 生成：python -I script/sc2_build/export_speech_catalog.py（不要手改）\n")
        f.write("# 每行：Class<TAB>SoundShort<TAB>Section<TAB>Key<TAB>Package\n")
        f.write("# 运行期按 (UObject 类名, 声音短名) 命中后调用 Core.dll Localize() 取样关卡文本；\n")
        f.write("# 同一 (Class,Sound) 多行时按顺序取第一个非空结果（解决同一声音名文本变体）。\n")
        for cls, short, sec, key, pkg in entries:
            f.write("%s\t%s\t%s\t%s\t%s\n" % (cls, short, sec, key, pkg))

    with open(REPORT, "w", encoding="utf-8", newline="\n") as f:
        f.write("# class\tsound\tkeys\ttext_preview\n")
        f.write("\n".join(report) + "\n")

    print("speech catalog: EN talk groups=%d entries=%d no_match=%d empty_all=%d"
          % (len(en_groups), len(entries), len(no_match), len(empty_all)))
    print("  out ->", OUT)
    for k, r in no_match:
        print("  no_match:", k, r[2], "line", r[3])
    for k, ts in empty_all:
        print("  empty_text:", k, [t[1] for t in ts])
    # 统计同 (class,sound) 多候选的数量
    multi = collections.Counter((e[0].lower(), e[1].lower()) for e in entries)
    print("  multi-candidate keys:", sum(1 for v in multi.values() if v > 1))


if __name__ == "__main__":
    main()
