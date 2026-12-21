# -*- coding: utf-8 -*-
"""把 SC2Subtitle 运行期文件部署到游戏 system 目录 / 回滚。

目录结构与 SCSC 的 SC1Subtitle 一致：
  <游戏>\\system\\SC2Subtitle.asi
  <游戏>\\system\\SC2Subtitle\\SC2Subtitle.yaml
  <游戏>\\system\\SC2Subtitle\\SourceHanSansSC-VF.ttf      （缺字时 GDI 兜底）
  <游戏>\\system\\SC2Subtitle\\pages\\atlas_<px>.bgra       （思源预渲染字集页）
  <游戏>\\system\\SC2Subtitle\\pages\\metrics_<px>.txt
  <游戏>\\system\\dump\\SC2Subtitle.log（运行时生成）

用法（在项目根执行）：
  python script/scpt_asi/deploy.py status
  python script/scpt_asi/deploy.py loader      # dinput8.dll（Ultimate ASI Loader，已存在则跳过）
  python script/scpt_asi/deploy.py asi         # SC2Subtitle.asi + SC2Subtitle\\*（yaml + ttf）
  python script/scpt_asi/deploy.py text        # update\\Localization\\English\\*.int（简中）
  python script/scpt_asi/deploy.py all
  python script/scpt_asi/deploy.py fontonly    # 仅字体注入验证：无 Goldberg、无字幕/绘制钩子
  python script/scpt_asi/deploy.py rollback    # 删除本插件所有文件（保留 loader）

约定：
  - 只增删本插件自己的文件，不覆盖游戏原始 .int（简中走 update\\ 覆盖层）。
  - 旧的 SCPTFont.asi / SCPTFont.ini / SCPTFont\\ 会被清理，避免重复加载。
"""
import os
import shutil
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\system"
TOOL = os.path.join(ROOT, "tool", "SCPTFontASI")
DATA = os.path.join(TOOL, "SC2Subtitle")
CHS = os.path.join(ROOT, "localization", "txt", "CHS")

GLOBAL_INI = """[GlobalSets]
DebugLog=1

[FileLoader]
; Ultimate ASI Loader file overlay chain, highest priority first
OverloadFromFolder=update
"""

# 字体注入验证配置：只保留“引擎自己采样注入页”这一条链路。
# - render=0 / blit=0：不装 Present/Unlock/SetRes、也不装逐字绘制钩子，插件完全不碰 D3D
#   （仅 Canvas 文本函数钩子负责在第一次画字前把 UFont 的页换成 DXT3 图集）
# - hookmask=15：1 WrappedPrint / 2 ClippedPrint / 4 TextSize / 8 ClippedStrLen
# - inject_page=1 / inject_override=0：引擎按 UTexture 原 Format(DXT3) 自己建纹理
# - subtitle/sub_id/decinit/chatter/sendreq/banklog 全关：不装 SND/Echelon 字幕钩子
# 该配置不需要 Goldberg；原版 upc_r2_loader.dll 原样保留。
FONTONLY_SWITCHES = {
    "render": "0",
    "blit": "0",
    "hookmask": "15",
    "engine_draw": "1",
    "inject_page": "1",
    "inject_override": "0",
    "subtitle": "0",
    "sub_talk": "0",
    "chatter": "0",
    "sub_speech": "0",
    "sub_id": "0",
    "sub_size": "0",
    "decinit": "0",
    "banklog": "0",
    "sendreq": "0",
    "teststring": "0",
    "crash": "1",
    "video": "0",          # 仅字体注入验证：不装 Bink 钩子
}


def _apply_yaml_switches(text, switches):
    """把 yaml 里已有键改成指定值（保留行尾注释），缺的键追加到末尾。"""
    import re
    pat = re.compile(r"^([ \t]*[A-Za-z_][A-Za-z0-9_]*[ \t]*=[ \t]*)([^#\r\n]*?)([ \t]*#.*)?$")
    seen = set()
    out = []
    for line in text.splitlines():
        m = pat.match(line)
        if not m:
            out.append(line)
            continue
        key = m.group(1).split("=", 1)[0].strip()
        if key in switches:
            seen.add(key)
            tail = m.group(3) or ""
            out.append("%s%s%s" % (m.group(1), switches[key], tail))
        else:
            out.append(line)
    missing = [(k, v) for k, v in switches.items() if k not in seen]
    if missing:
        out.append("")
        out.append("# ---- fontonly 验证模式（脚本自动补写）----")
        for k, v in missing:
            out.append("%s=%s" % (k, v))
    return "\n".join(out) + "\n"


def _p(*parts):
    return os.path.join(GAME, *parts)


def ensure_loader():
    dst = _p("dinput8.dll")
    src = os.path.join(ROOT, "tool", "Ultimate-ASI-Loader", "dinput8.dll")
    if os.path.exists(dst):
        print("[loader] 已存在：", dst)
        return
    shutil.copy2(src, dst)
    print("[loader] 已复制：", dst)


def _cleanup_legacy():
    for name in ("SCPTFont.asi", "SCPTFont.ini"):
        p = _p(name)
        if os.path.exists(p):
            os.remove(p)
            print("[clean] 删除旧文件", p)
    for d in ("SCPTFont",):
        p = _p(d)
        if os.path.isdir(p):
            shutil.rmtree(p)
            print("[clean] 删除旧目录", p)


def deploy_asi():
    _cleanup_legacy()
    src = os.path.join(TOOL, "SC2Subtitle.asi")
    dst = _p("SC2Subtitle.asi")
    shutil.copy2(src, dst)
    print("[asi] %s (%d B)" % (dst, os.path.getsize(dst)))

    out = _p("SC2Subtitle")
    os.makedirs(out, exist_ok=True)
    # v1.2.0：speech 文本改由 Subtitle_speech.txt + Core Localize 取样关卡文本；
    # talk 仍用 Subtitle_talk.txt [SubTitle]。不再部署 Subtitles.txt。
    for name in ("SC2Subtitle.yaml", "WenQuanYi.Bitmap.Song.16px.ttf", "Subtitle_talk.txt", "Subtitle_speech.txt"):
        # Subtitle_talk.txt / Subtitle_speech.txt 由 script/sc2_build 生成在 data/ 下
        s = os.path.join(TOOL, "data", name) if name in ("Subtitle_talk.txt", "Subtitle_speech.txt") else os.path.join(DATA, name)
        d = os.path.join(out, name)
        shutil.copy2(s, d)
        print("[data] %s (%d B)" % (d, os.path.getsize(d)))
    for legacy in ("leaf_sizes.txt", "mid_map.txt", "chatter.txt", "Subtitles.txt", "subtitle.txt", "speech_catalog.txt"):
        p = os.path.join(out, legacy)
        if os.path.exists(p):
            os.remove(p)
            print("[clean] 删除旧字幕表", p)

    # 过场视频字幕：SC2Subtitle\VideoSubs\*.srt（命名 = 视频名，如 11_intro.srt）
    vidsrc = os.path.join(TOOL, "VideoSubs")
    viddst = os.path.join(out, "VideoSubs")
    os.makedirs(viddst, exist_ok=True)
    vn = 0
    if os.path.isdir(vidsrc):
        for name in sorted(os.listdir(vidsrc)):
            if not name.lower().endswith(".srt"):
                continue
            s = os.path.join(vidsrc, name)
            if os.path.isfile(s):
                shutil.copy2(s, os.path.join(viddst, name))
                vn += 1
    print("[video] %d 个 SRT -> %s" % (vn, viddst))

    # 字集页：atlas_<px>.bgra + metrics_<px>.txt（离线由 script/scpt_font/gen_atlas.py 生成）
    pages_src = os.path.join(TOOL, "data")
    pages_dst = os.path.join(out, "pages")
    os.makedirs(pages_dst, exist_ok=True)
    n = 0
    total = 0
    for name in sorted(os.listdir(pages_src)):
        if not (name.startswith("atlas_") and name.endswith(".bgra")) and \
           not (name.startswith("metrics_") and name.endswith(".txt")):
            continue
        s = os.path.join(pages_src, name)
        if not os.path.isfile(s):
            continue
        d = os.path.join(pages_dst, name)
        shutil.copy2(s, d)
        n += 1
        total += os.path.getsize(s)
    # 2026-12-15 注入口页：<Font>.dxt1 + .tsv
    inj_src = os.path.join(ROOT, "package", "ref", "inject_pages")
    if os.path.isdir(inj_src):
        for name in sorted(os.listdir(inj_src)):
            if not (name.endswith(".dxt3") or name.endswith(".tsv") or name.endswith(".dxt1") or name.endswith(".bgra")):
                continue
            s = os.path.join(inj_src, name)
            if not os.path.isfile(s):
                continue
            d = os.path.join(pages_dst, name)
            shutil.copy2(s, d)
            n += 1
            total += os.path.getsize(s)
    print("[pages] %d 个文件 -> %s（%.1f MB）" % (n, pages_dst, total / 1048576.0))

    with open(_p("global.ini"), "w", encoding="ascii", newline="\r\n") as f:
        f.write(GLOBAL_INI)


def deploy_fontonly():
    """仅字体注入验证：不部署 Goldberg，不装字幕/绘制钩子。

    只复制：dinput8.dll、SC2Subtitle.asi、SC2Subtitle\\{yaml, WQY16.ttf, pages\\*.dxt3/.tsv}、
    update\\Localization\\English\\*.int、global.ini。
    游戏目录里的原版 upc_r2_loader.dll 保持原样（不复制本项目的任何替代 DLL）。
    """
    ensure_loader()
    _cleanup_legacy()

    src = os.path.join(TOOL, "SC2Subtitle.asi")
    dst = _p("SC2Subtitle.asi")
    shutil.copy2(src, dst)
    print("[asi] %s (%d B)" % (dst, os.path.getsize(dst)))

    out = _p("SC2Subtitle")
    os.makedirs(out, exist_ok=True)

    with open(os.path.join(DATA, "SC2Subtitle.yaml"), "r", encoding="utf-8") as f:
        base = f.read()
    yml = _apply_yaml_switches(base, FONTONLY_SWITCHES)
    ypath = os.path.join(out, "SC2Subtitle.yaml")
    with open(ypath, "w", encoding="utf-8", newline="\n") as f:
        f.write(yml)
    print("[cfg] %s (fontonly: render=0 blit=0 hookmask=15 subtitle=0)" % ypath)

    ttf = "WenQuanYi.Bitmap.Song.16px.ttf"
    d = os.path.join(out, ttf)
    shutil.copy2(os.path.join(DATA, ttf), d)
    print("[data] %s (%d B)" % (d, os.path.getsize(d)))

    # 注入页只要 <Font>.dxt3 + .tsv；atlas_*/metrics_* 属于字幕自绘方案，本次不部署。
    inj_src = os.path.join(ROOT, "package", "ref", "inject_pages")
    pages_dst = os.path.join(out, "pages")
    os.makedirs(pages_dst, exist_ok=True)
    n = total = 0
    for name in sorted(os.listdir(inj_src)):
        if not (name.endswith(".dxt3") or name.endswith(".tsv")):
            continue
        s = os.path.join(inj_src, name)
        if not os.path.isfile(s):
            continue
        d = os.path.join(pages_dst, name)
        shutil.copy2(s, d)
        n += 1
        total += os.path.getsize(s)
    print("[pages] %d 个文件 -> %s（%.1f MB）" % (n, pages_dst, total / 1048576.0))

    deploy_text()

    with open(_p("global.ini"), "w", encoding="ascii", newline="\r\n") as f:
        f.write(GLOBAL_INI)
    print("[cfg] %s (OverloadFromFolder=update)" % _p("global.ini"))

    upc = _p("upc_r2_loader.dll")
    if os.path.exists(upc):
        print("[goldberg] 未部署（保留原版 %s, %d B）" % (upc, os.path.getsize(upc)))
    else:
        print("[goldberg] 未部署；游戏目录也没有 upc_r2_loader.dll")


def deploy_loading():
    """载入图覆盖层：localization/loading/English/*.tga -> system\\update\\LoadingScreens\\English。

    Ultimate ASI Loader 的 FileLoader 会把游戏对 LoadingScreens\\English\\*.tga 的读取
    重定向到 update\\ 下同名文件；和 .int 文本覆盖同一机制。
    """
    src = os.path.join(ROOT, "localization", "loading", "English")
    out = _p("update", "LoadingScreens", "English")
    os.makedirs(out, exist_ok=True)
    n = total = 0
    if os.path.isdir(src):
        for name in sorted(os.listdir(src)):
            if not name.lower().endswith(".tga"):
                continue
            s = os.path.join(src, name)
            if not os.path.isfile(s):
                continue
            d = os.path.join(out, name)
            shutil.copy2(s, d)
            n += 1
            total += os.path.getsize(s)
    print("[loading] %d 个 .tga -> %s（%.1f MB）" % (n, out, total / 1048576.0))


def deploy_text():
    out = _p("update", "Localization", "English")
    os.makedirs(out, exist_ok=True)
    n = 0
    total = 0
    for name in sorted(os.listdir(CHS)):
        if not name.lower().endswith(".int"):
            continue
        src = os.path.join(CHS, name)
        dst = os.path.join(out, name)
        shutil.copy2(src, dst)
        n += 1
        total += os.path.getsize(src)
    # WSF 兼容键已并入基础 CHS（英文原值），这里不再叠加任何 WSF 文本层。
    print("[text] %d 个 .int -> %s（%.1f KB）" % (n, out, total / 1024.0))


def status():
    rows = [
        ("dinput8.dll", _p("dinput8.dll")),
        ("SC2Subtitle.asi", _p("SC2Subtitle.asi")),
        ("SC2Subtitle\\", _p("SC2Subtitle")),
        ("global.ini", _p("global.ini")),
        ("update\\", _p("update")),
        ("dump\\SC2Subtitle.log", _p("dump", "SC2Subtitle.log")),
    ]
    for label, path in rows:
        if os.path.isdir(path):
            print("  %-24s DIR  %d files" % (label, len(os.listdir(path))))
        elif os.path.exists(path):
            print("  %-24s %10d B" % (label, os.path.getsize(path)))
        else:
            print("  %-24s --" % label)


def rollback(keep_loader=True):
    for name in ("SC2Subtitle.asi", "SCPTFont.asi", "SCPTFont.ini"):
        p = _p(name)
        if os.path.exists(p):
            os.remove(p)
            print("[rm]", p)
    for d in ("SC2Subtitle", "SCPTFont", "update"):
        p = _p(d)
        if os.path.isdir(p):
            shutil.rmtree(p)
            print("[rm]", p)
    if not keep_loader:
        p = _p("dinput8.dll")
        if os.path.exists(p):
            os.remove(p)
            print("[rm]", p)
    print("[rollback] 完成（游戏原始文件未改动）")


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "status"
    if cmd == "status":
        status()
    elif cmd == "loader":
        ensure_loader()
    elif cmd == "asi":
        deploy_asi()
    elif cmd == "fontonly":
        deploy_fontonly()
        status()
    elif cmd == "text":
        deploy_text()
    elif cmd == "loading":
        deploy_loading()
    elif cmd == "all":
        ensure_loader()
        deploy_asi()
        deploy_text()
        deploy_loading()
        status()
    elif cmd == "rollback":
        rollback("--all" not in sys.argv)
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
