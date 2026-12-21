#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""SC2Subtitle 冒烟/回归检查（只读，不启动游戏）。

检查项：
  1. 产物一致性：tool / out/CHS / 游戏目录三处 SC2Subtitle.asi 与数据文件哈希一致；
  2. 资源完整性：四套字体页、图集、metrics、yaml、字体、22 个 update .int；
  3. 字幕数据不变量：Subtitle_talk.txt 4937 条 / 3905 非空，Subtitle_speech.txt 689 行 / 673 键；
  4. 最近一次运行日志的回归断言（GMalloc 切换、4 套字体 INJECT OK、字幕闸门命中、无错误级日志、
     日志后无新的 SC2Subtitle_crash_* 转储）。

用法：
  python -I script/scpt_asi/smoke_check.py
  python -I script/scpt_asi/smoke_check.py --skip-log
  python -I script/scpt_asi/smoke_check.py --log <SC2Subtitle.log 路径>
"""
import argparse
import hashlib
import os
import re
import sys
import time

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, "tool", "SCPTFontASI")
OUT = os.path.join(ROOT, "out", "CHS")
GAME_DEFAULT = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\system"

fails = []
passes = 0


def check(cond, label, detail=""):
    global passes
    if cond:
        passes += 1
        print("ok   " + label + (("  " + detail) if detail else ""))
    else:
        fails.append(label + (("  " + detail) if detail else ""))
        print("FAIL " + label + (("  " + detail) if detail else ""))


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def same3(rel_tool, rel_out, rel_game, game, label):
    paths = [os.path.join(TOOL, rel_tool), os.path.join(OUT, rel_out), os.path.join(game, rel_game)]
    missing = [p for p in paths if not os.path.isfile(p)]
    if missing:
        check(False, label, "missing: " + missing[0])
        return None
    hs = [sha256(p) for p in paths]
    check(hs[0] == hs[1] == hs[2], label, "sha256=" + hs[0][:16] + "…")
    return hs[0]


def count_cjk(data):
    text = data.decode("utf-16-le", "ignore")
    return sum(1 for c in text if "\u4e00" <= c <= "\u9fff")


def parse_talk(path):
    section = None
    total = nonempty = 0
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.strip()
            if not line or line.startswith("#") or line.startswith("[##]"):
                continue
            if line.startswith("[") and line.endswith("]"):
                section = line[1:-1]
                continue
            if section == "SubTitle" and "=" in line:
                total += 1
                if line.split("=", 1)[1].strip():
                    nonempty += 1
    return total, nonempty


def parse_speech(path):
    rows = 0
    keys = set()
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 5:
                continue
            rows += 1
            keys.add((parts[0].lower(), parts[1].lower()))
    return rows, len(keys)


def check_artifacts(game):
    print("== 产物与数据 ==")
    same3("SC2Subtitle.asi", "system/SC2Subtitle.asi", "SC2Subtitle.asi", game, "ASI 三处一致")
    asi = os.path.join(TOOL, "SC2Subtitle.asi")
    blob = open(asi, "rb").read()
    m = re.search(rb"\b1\.2\.\d+\b", blob)
    ver = m.group(0).decode() if m else "?"
    check(blob[:2] == b"MZ", "ASI 为 PE 文件")
    check(b"InitializeASI" in blob, "ASI 导出 InitializeASI 字符串")
    check(b"=== SC2Subtitle.asi v%s attached" in blob and ver.encode() in blob, "ASI 含版本横幅与版本号")
    print("     version=" + ver)

    spec = os.path.join(OUT, "system", "SC2Subtitle", "SC2Subtitle.yaml")
    check(os.path.isfile(spec), "out/CHS 含 SC2Subtitle.yaml")
    ttf = os.path.join(OUT, "system", "SC2Subtitle", "WenQuanYi.Bitmap.Song.16px.ttf")
    check(os.path.isfile(ttf), "out/CHS 含 WenQuanYi 字体")
    readme = os.path.join(OUT, "安装说明.txt")
    if os.path.isfile(readme):
        txt = open(readme, "r", encoding="utf-8", errors="replace").read()
        check(("v" + ver) in txt, "安装说明.txt 版本号与 ASI 一致", "v" + ver)

    talk_t = os.path.join(TOOL, "data", "Subtitle_talk.txt")
    speech_t = os.path.join(TOOL, "data", "Subtitle_speech.txt")
    same3("data/Subtitle_talk.txt", "system/SC2Subtitle/Subtitle_talk.txt",
          r"SC2Subtitle\Subtitle_talk.txt", game, "Subtitle_talk.txt 三处一致")
    same3("data/Subtitle_speech.txt", "system/SC2Subtitle/Subtitle_speech.txt",
          r"SC2Subtitle\Subtitle_speech.txt", game, "Subtitle_speech.txt 三处一致")

    total, nonempty = parse_talk(talk_t)
    check(total == 4937, "Subtitle_talk.txt 条目数=4937", "total=%d" % total)
    check(nonempty == 3905, "Subtitle_talk.txt 非空条目=3905", "nonempty=%d" % nonempty)
    rows, keys = parse_speech(speech_t)
    check(rows == 689, "Subtitle_speech.txt 行数=689", "rows=%d" % rows)
    check(keys == 673, "Subtitle_speech.txt (类,声音) 键数=673", "keys=%d" % keys)

    # 注入页 / 图集 / metrics
    pages = os.path.join(OUT, "system", "SC2Subtitle", "pages")
    want = []
    for font in ("ETextFont", "EHUDFont", "ETitleFont", "ETitleBoldFont"):
        want += [font + ".dxt3", font + ".tsv"]
    for px in (12, 14, 16, 18, 24, 28, 32, 36):
        want += ["atlas_%d.bgra" % px, "metrics_%d.txt" % px]
    missing = [f for f in want if not os.path.isfile(os.path.join(pages, f))]
    check(not missing, "out/CHS pages 资源齐全(24)", "missing=%d" % len(missing))
    if not missing:
        ok = True
        for f in want:
            gp = os.path.join(game, "SC2Subtitle", "pages", f)
            if not os.path.isfile(gp) or os.path.getsize(gp) != os.path.getsize(os.path.join(pages, f)):
                ok = False
                break
        check(ok, "游戏 pages 与 out/CHS 大小一致")

    # update 文本
    for base, label in ((os.path.join(OUT, "system", "update", "Localization", "English"), "out/CHS"),
                        (os.path.join(game, "update", "Localization", "English"), "游戏")):
        ints = sorted(f for f in os.listdir(base) if f.lower().endswith(".int"))
        cjk = 0
        for f in ints:
            data = open(os.path.join(base, f), "rb").read()
            if count_cjk(data) > 0:
                cjk += 1
        check(len(ints) == 22, "%s update .int 数量=22" % label, "n=%d" % len(ints))
        check(cjk == 20, "%s update .int 含中文=20（2 个文件本身无中文文本）" % label, "cjk=%d" % cjk)
    hud = os.path.join(game, "update", "Localization", "English", "HUD.int")
    if os.path.isfile(hud):
        t = open(hud, "rb").read().decode("utf-16-le", "ignore")
        check("CHECKPOINT" in t, "游戏 HUD.int 含 WSF 兼容键 CHECKPOINT")

    # 旧数据文件不应残留
    legacy = ["Subtitle.txt", "subtitle.txt", "speech_catalog.txt", "Subtitles.txt"]
    left = [f for f in legacy if os.path.exists(os.path.join(game, "SC2Subtitle", f))]
    check(not left, "游戏 SC2Subtitle 无旧数据文件残留", ",".join(left))
    left_out = [f for f in legacy if os.path.exists(os.path.join(OUT, "system", "SC2Subtitle", f))]
    check(not left_out, "out/CHS SC2Subtitle 无旧数据文件残留", ",".join(left_out))
    return ver


def check_log(log_path):
    print("== 运行日志回归 ==")
    if not os.path.isfile(log_path):
        check(False, "日志存在", log_path)
        return
    text = open(log_path, "r", encoding="utf-8", errors="replace").read()
    lines = text.splitlines()
    m = re.search(r"=== SC2Subtitle\.asi v([\d.]+) loaded", text)
    check(bool(m), "日志版本横幅", ("v" + m.group(1)) if m else "")
    check("uef_hook=yes)" in text or "(watch-thread)" in text, "[CRASH] handler ready",
          "watch-thread" if "(watch-thread)" in text else "uef_hook=yes")
    check("[MOD] init complete (4 modules)" in text, "4 个模块初始化完成")
    check("GMalloc: object " in text, "GMalloc 已切换到游戏自定义分配器",
          (re.search(r"GMalloc: object (\S+) -> (\S+)", text) or [None, "", ""])[0] or "")
    check("GMalloc chars failed" not in text, "无 GMalloc chars failed")
    inj = re.findall(r"INJECT OK font=\S+ \((\w+)\)", text)
    check(sorted(inj) == sorted(["ETitleBoldFont", "ETitleFont", "ETextFont", "EHUDFont"]),
          "4 套字体 INJECT OK", ",".join(inj))
    check("FONT PATCH: GMalloc" not in text, "无 FONT PATCH 分配失败")
    for pat in ("[GATE] main speech hit", "[GATE] bark hit", "[GATE] main speech consumed"):
        check(pat in text, "出现 " + pat, "×%d" % text.count(pat))
    sub_main = len(re.findall(r"\[SUB\] main ", text))
    sub_bark = len(re.findall(r"\[SUB\] bark ", text))
    check(sub_main + sub_bark > 0, "字幕通道有输出", "main=%d bark=%d" % (sub_main, sub_bark))
    errlines = [l for l in lines if "][E] " in l]
    check(not errlines, "无错误级日志 [E]", "n=%d" % len(errlines))
    for bad in ("level_text empty", "key unresolved", "catalog miss"):
        check(bad not in text, "无 " + bad)

    dump_dir = os.path.dirname(log_path)
    crashes = [f for f in os.listdir(dump_dir)
               if f.startswith("SC2Subtitle_crash_") and f.endswith(".txt")]
    log_m = os.path.getmtime(log_path)
    newer = [f for f in crashes if os.path.getmtime(os.path.join(dump_dir, f)) >= log_m]
    newest = max(crashes, key=lambda f: os.path.getmtime(os.path.join(dump_dir, f))) if crashes else None
    check(not newer, "本轮日志之后无新的崩溃转储",
          "newest=" + (newest or "none"))
    prev = log_path + ".prev"
    check(os.path.isfile(prev), "上一轮日志保留为 .prev")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=GAME_DEFAULT)
    ap.add_argument("--log", default=None)
    ap.add_argument("--skip-log", action="store_true")
    args = ap.parse_args()
    game = args.game
    log_path = args.log or os.path.join(game, "dump", "SC2Subtitle.log")
    print("root =", ROOT)
    print("game =", game)
    check_artifacts(game)
    if not args.skip_log:
        check_log(log_path)
    print()
    print("RESULT: %s  (pass=%d fail=%d)" % ("PASS" if not fails else "FAIL", passes, len(fails)))
    for f in fails:
        print("  - " + f)
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
