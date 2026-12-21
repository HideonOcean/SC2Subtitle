# -*- coding: utf-8 -*-
"""SCPT（细胞分裂2）简中重编译一键流程（模仿 SCSC/script/eng_build.py）。

  1) 读 tool/SC2_CHS_Attempt/config.yaml 的 ttf / height
  2) sync  Engine/Classes/Canvas.uc 的 4 个 TrueTypeFontFactory
  3) deploy localization/txt/CHS/*.int -> System/Localization/English（UTF-16LE+BOM）
  4) selfcheck（字体已安装 / 路径 / 源文件 / UCC）
  5) CompileAll.cmd（13 包全量）
  6) 判定 Success - 0 error(s), 0 warnings + 13 个 .u
  7) package -> out/SC2_CHS（13 .u + LOCALIZATION）
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import winreg

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TREE = os.path.join(ROOT, "tool", "SC2_CHS_Attempt")
SYSTEM = os.path.join(TREE, "System")
CONFIG = os.path.join(TREE, "config.yaml")
CANVAS = os.path.join(TREE, "Engine", "Classes", "Canvas.uc")
CHS_TXT = os.path.join(ROOT, "localization", "txt", "CHS")
OUT = os.path.join(ROOT, "out", "SC2_CHS")
LOG = os.path.join(ROOT, "out", "sc2_compile.log")

PACKAGES = ["Core", "Engine", "Editor", "GUI", "UWindow", "UDebugMenu",
            "Echelon", "EchelonCharacter", "EchelonEffect", "EchelonGameObject",
            "EchelonHUD", "EchelonIngredient", "EchelonPattern"]
FONT_NAMES = ("ETextFont", "ETitleFont", "ETitleBoldFont", "EHUDFont")


def read_config():
    cfg = {}
    for line in open(CONFIG, encoding="utf-8"):
        line = line.split("#", 1)[0].strip()
        if "=" in line:
            k, v = line.split("=", 1)
            cfg[k.strip()] = v.strip().strip('"')
    ttf, height = cfg.get("ttf", ""), cfg.get("height", "12")
    if not ttf:
        sys.exit("config.yaml 缺 ttf=")
    return ttf, int(height)


def font_installed(name):
    found = []
    for root, path in ((winreg.HKEY_CURRENT_USER, r"SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts"),
                       (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts")):
        try:
            with winreg.OpenKey(root, path) as k:
                for i in range(winreg.QueryInfoKey(k)[1]):
                    n, v, _ = winreg.EnumValue(k, i)
                    if name.lower() in n.lower() or name.lower() in str(v).lower():
                        found.append(n)
        except OSError:
            pass
    return found


def sync_fonts(ttf, height):
    text = open(CANVAS, encoding="utf-8").read()
    n = 0
    for name in FONT_NAMES:
        pat = re.compile(r'^[ \t]*#exec new TrueTypeFontFactory Name=%s\b.*$' % name, re.M)
        repl = (f'\t#exec new TrueTypeFontFactory Name={name} FontName="{ttf}" '
                f'Height={height} AntiAlias=1 CharactersPerPage=128 '
                f'Path=..\\System\\Localization\\English Wildcard=*.int')
        text, k = pat.subn(lambda m: repl, text)
        if k != 1:
            sys.exit(f"Canvas.uc: {name} 的 TrueTypeFontFactory 行数={k}（应为 1）")
        n += k
    if len(re.findall(r'Name=Verdana\b', text)) > 1:
        sys.exit("Canvas.uc 有重复的 Verdana")
    open(CANVAS, "w", encoding="utf-8", newline="").write(text.replace("\r\n", "\n").replace("\n", "\r\n"))
    print(f"[sync] Canvas.uc: {n} 个字体 = {ttf} / {height}px，Path=..\\System\\Localization\\English")


def deploy_int():
    dst = os.path.join(SYSTEM, "Localization", "English")
    os.makedirs(dst, exist_ok=True)
    files = sorted(f for f in os.listdir(CHS_TXT) if f.lower().endswith(".int"))
    for name in files:
        raw = open(os.path.join(CHS_TXT, name), "rb").read()
        if raw[:2] == b"\xff\xfe":
            text = raw[2:].decode("utf-16-le")
        elif raw[:2] == b"\xfe\xff":
            text = raw[2:].decode("utf-16-be")
        else:
            try:
                text = raw.decode("utf-8-sig")
            except UnicodeDecodeError:
                text = raw.decode("gbk")
        text = text.replace("\r\n", "\n").replace("\r", "\n").replace("\n", "\r\n")
        open(os.path.join(dst, name), "wb").write(b"\xff\xfe" + text.encode("utf-16-le"))
    print(f"[deploy] {len(files)} 个 .int -> System/Localization/English（UTF-16LE+BOM）")


def selfcheck(ttf):
    problems = []
    inst = font_installed(ttf)
    if not inst:
        problems.append(f"字体未安装：{ttf}")
    else:
        print(f"[check] 字体已安装：{inst[0]}")

    text = open(CANVAS, encoding="utf-8").read()
    for name in FONT_NAMES:
        m = re.search(r'Name=%s\b[^\r\n]*' % name, text)
        if not m or f'FontName="{ttf}"' not in m.group(0):
            problems.append(f"Canvas.uc {name} 字体不是 {ttf}")
        if m and r"Path=..\System\Localization\English" not in m.group(0):
            problems.append(f"Canvas.uc {name} Path 不是 ..\\System\\Localization\\English")
    if re.search(r'#If[nN]?DefChinese', text):
        problems.append("Canvas.uc 仍有 #IfDefChinese 条件")
    for f in glob.glob(os.path.join(TREE, "*", "Classes", "*.uc")):
        if "Array type was not detected" in open(f, encoding="utf-8", errors="ignore").read():
            problems.append("源码仍有 Array type 占位：" + os.path.basename(f))
            break

    n_uc = len(glob.glob(os.path.join(TREE, "*", "Classes", "*.uc")))
    n_int = len(glob.glob(os.path.join(SYSTEM, "Localization", "English", "*.int")))
    for f in ("UCC.exe", "Editor.dll", "Editor.u", "Core.dll", "Engine.dll"):
        if not os.path.exists(os.path.join(SYSTEM, f)):
            problems.append("System 缺 " + f)
    print(f"[check] 源码 {n_uc} 个 .uc；LOCALIZATION {n_int} 个 .int；UCC/Editor/官方 DLL 就位")
    if problems:
        print("[check] 失败：")
        for p in problems:
            print("  -", p)
        sys.exit(1)
    print("[check] OK")


def backup_prev():
    prev = os.path.join(ROOT, "backup", "SC2_prev_build")
    os.makedirs(prev, exist_ok=True)
    n = 0
    for pkg in PACKAGES:
        u = os.path.join(SYSTEM, pkg + ".u")
        if os.path.exists(u):
            shutil.copy2(u, os.path.join(prev, pkg + ".u"))
            n += 1
    if n:
        print(f"[backup] 上一版 {n} 个 .u -> {prev}")


def restore_baseline():
    src = os.path.join(ROOT, "backup", "SCPT_official_CHT_20261124")
    if not os.path.isdir(src):
        print("[restore] 找不到官方 .u 备份，跳过")
        return
    n = 0
    for pkg in PACKAGES:
        s = os.path.join(src, pkg + ".u")
        if os.path.exists(s):
            shutil.copy2(s, os.path.join(SYSTEM, pkg + ".u"))
            n += 1
    print(f"[restore] 已恢复官方繁中基线 {n} 个 .u（编译失败不留半成品）")


def compile_all():
    backup_prev()
    os.makedirs(os.path.dirname(LOG), exist_ok=True)
    cmd = ["cmd", "/c", os.path.join(TREE, "CompileAll.cmd")]
    print("[compile] " + " ".join(cmd))
    try:
        p = subprocess.run(cmd, cwd=TREE, input="N\r\nN\r\n",
                           capture_output=True, text=True, timeout=900,
                           encoding="mbcs", errors="replace")
        out = (p.stdout or "") + (p.stderr or "")
    except subprocess.TimeoutExpired as e:
        out = "TIMEOUT: " + str(e)
    open(LOG, "w", encoding="utf-8").write(out)
    print(f"[compile] 日志 -> {LOG}（{len(out)} 字符）")
    if "-1073741511" in out or "0xC0000139" in out:
        print("[compile] UCC 无法加载：与 SCPT 2004 Core.dll 的导出/构建不匹配（详见 工作要点 §SC2 重编译）")
    return out


def judge(out):
    built = [p for p in PACKAGES if os.path.exists(os.path.join(SYSTEM, p + ".u"))]
    ok_line = bool(re.search(r"Success\s*-\s*0\s+error\(s\),\s*0\s+warning", out, re.I))
    print(f"[judge] .u={len(built)}/13；Success 0/0 = {ok_line}")
    if not ok_line:
        lines = [x for x in out.splitlines() if x.strip()]
        print("[judge] 日志末尾：")
        for x in lines[-30:]:
            print("   ", x)
    return ok_line and len(built) == 13


def package():
    dst = OUT
    if os.path.isdir(dst):
        for name in os.listdir(dst):
            p = os.path.join(dst, name)
            if os.path.isdir(p):
                shutil.rmtree(p)
            else:
                os.remove(p)
    os.makedirs(os.path.join(dst, "LOCALIZATION"), exist_ok=True)
    for pkg in PACKAGES:
        shutil.copy2(os.path.join(SYSTEM, pkg + ".u"), os.path.join(dst, pkg + ".u"))
    src = os.path.join(SYSTEM, "Localization", "English")
    for f in glob.glob(os.path.join(src, "*.int")):
        shutil.copy2(f, os.path.join(dst, "LOCALIZATION", os.path.basename(f)))
    print(f"[package] {dst}: 13 .u + {len(glob.glob(os.path.join(dst, 'LOCALIZATION', '*.int')))} .int")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sync-only", action="store_true")
    ap.add_argument("--no-compile", action="store_true")
    args = ap.parse_args()
    ttf, height = read_config()
    sync_fonts(ttf, height)
    deploy_int()
    selfcheck(ttf)
    if args.sync_only or args.no_compile:
        return
    out = compile_all()
    if judge(out):
        package()
    else:
        restore_baseline()
        print("[build] 编译未通过，未打包")


if __name__ == "__main__":
    main()
