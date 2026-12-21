// ---- 通用：版本、全局、字符串、配置 ----
#include "core/log.h"
#include "core/crash.h"

// 版本号（正式版）：日志首行会打印，便于对号和排查
#define ASI_VERSION "1.2.8"

static HMODULE g_self;
static HINSTANCE g_hInst;
static wchar_t g_dirW[MAX_PATH];
static char g_dirA[MAX_PATH];
static wchar_t g_dataDirW[MAX_PATH];      // <asi目录>\SC2Subtitle
static char g_dataDirA[MAX_PATH];
static char g_dumpDirA[MAX_PATH];
static wchar_t g_dumpDirW[MAX_PATH];
static LONG g_inited = 0;

// UObject::GetName（字体/声音对象名）
typedef const wchar_t* (__attribute__((thiscall)) *GetName_t)(void* obj);
static GetName_t g_getName = nullptr;
// 折行（画布像素宽；定义在字幕一节）
static void SplitLines(const wchar_t* text, float maxW, int px, float spaceX,
                       std::vector<std::wstring>& out);

// ---- 配置 ----
static int  g_hookMask = 111;   // 1 WP / 2 CP / 4 TextSize / 8 ClippedStrLen / 16 WrapStringToArray(安全版) / 32 图块探针
static int  g_render = 1;
static int  g_crashEnabled = 1;
static float g_sizeScale = 1.0f;
static float g_lineHeight = 1.0f;
static std::string g_fontFile = "SourceHanSansSC-VF.ttf";
static std::string g_fontFace = "";
enum { BACKEND_ATLAS = 0, BACKEND_GDI = 1 };
static int g_backend = BACKEND_ATLAS;          // atlas = 预渲染页（默认）；gdi = 运行时出字
static std::string g_pageSub = "pages";        // 图集页相对数据目录的子目录
static int g_uiMode = 0;                       // 0=auto 1=固定 g_uiW×g_uiH 2=不缩放
static int g_uiW = 640, g_uiH = 480;
static float g_offX = 0.0f, g_offY = 0.0f;    // 全局像素微调（正 = 右/下）
static int   g_engineDraw = 1;                 // 1 = 不接管绘制，改为替换 UFont 让引擎自己画（阶段 A）
static int   g_inlineDraw = 1;                 // 1 = 引擎画字的当口就地画（保证层级正确）；0 = 攒到 Present
static int   g_engineFit = 0;                  // 0 = 640×480 拉伸铺满（按轴）；1 = 等比 + 居中留边
static int   g_textBright = 0;                 // 0..100：把画字颜色往白色提亮（A/B 用）
static int   g_textGain = 35;                  // 0..200：RGB 亮度增益（%）。夜视绿偏暗时直接乘亮，色相不变
static float g_glyphInset = 0.5f;              // 每个字形四边内缩（画布像素）：防止相邻汉字边缘粘连/重影
static IDirect3DDevice8* g_lastDev = nullptr;   // 诊断用：给 HookBlitText 查引擎留下的混合状态

static int   g_fontPx = 0;
// 字体页注入：把 UFont 页扩容成 2048×512 DXT3 图集，由引擎自己采样绘制
static int   g_injectPage = 1;
// 旧覆盖贴图实验（SetTexture/GetTexture 钩子 + 自建 D3D 纹理）。
// 注入图集尺寸：2048×512。左上 (0,0)-(512,256) 保留原版英文页，
// 原版 Characters 的 StartU/StartV 不变；CJK 网格从 x=512 开始（96 列 × 16px）。
static const int kAtlasW = 2048;
static const int kAtlasH = 512;
static const int kPageW = 512;
static const int kPageH = 256;
static std::unordered_map<void*, bool> g_injectedFonts;   // 已成功注入的 UFont*
static int   g_textStyle = 0;                   // 0=auto(跟随引擎) 1=alpha 2=additive
// ---- 字幕（移植官方繁中 DrawSubTitle 的行为：白字、640×480 空间、居中、逐行推进）----
static int   g_subEnabled = 1;
static float g_subY = 400.0f;
static DWORD g_subColor = 0xFFFFFFFF;
static int   g_subMsPerChar = 160, g_subMin = 600, g_subMax = 60000;
// 用音效对象里的字节长度算时长（比按字数估准）：ms = bytes * 1000 / bytesPerSec
static int   g_subUseSoundLen = 1;
static int   g_subSoundLenOff = 0x20;      // USound 里“字节长度”字段的偏移
static int   g_subBytesPerSec = 4000;      // IMA 8kHz 4-bit ≈ 4000 B/s；8bit PCM 用 8000
static std::unordered_map<unsigned, std::wstring> g_subTable;
// speech 关卡文本目录（Subtitle_speech.txt）：
//   (Pattern 类名, 声音短名) -> 关卡文本键（Section/Key/Package）候选列表。
// 运行时通过 Core.dll Localize() 直接取样关卡 .int（简中覆盖层），不存固定译文，
// 解决同一声音名在不同关卡/上下文的文本变体。
struct SpeechKey { std::wstring section, key, package; };
static int g_speechCatalogOn = 1;             // [speech_catalog]=true
static std::unordered_map<std::string, std::vector<SpeechKey> > g_speechCatalog;
// 官方繁中 Talk/Speech 闸门（区分 speech / talk）：
//   SPEECH：AEPattern::Speech（原生文本）或 AEPattern::Talk + 目录命中（关卡文本）
//   TALK  ：AEPattern::Talk 未命中目录 / EPawn::_Talk（含 bark）
// SND 样本到来时按类型消费：SPEECH -> speech 框，TALK -> 查 [SubTitle] -> talk 框。
enum GateKind { GATE_NONE = 0, GATE_SPEECH = 1, GATE_TALK = 2, GATE_BARK = 3 };
typedef const wchar_t* (__cdecl *CoreLocalize_t)(const wchar_t*, const wchar_t*, const wchar_t*, const wchar_t*, int);
typedef void* (__attribute__((thiscall)) *GetClass_t)(void* obj);
static CoreLocalize_t g_coreLocalize = nullptr;   // Core.dll ?Localize@@YAPB_WPB_W000H@Z
static GetClass_t g_getClass = nullptr;           // Core.dll ?GetClass@UObject@@QBEPAVUClass@@XZ
static void* g_gmalloc = nullptr;                 // Core.dll ?GMalloc@@3PAVFMalloc@@A 指向的 FMalloc 对象

// ---- 字幕通道（照 SCSC/SC1Subtitle：主框 = SPEECH + 非 bark TALK；bark 框 = bark）----
// 每条通道独立仲裁：同文本忽略、最短可见、单槽挂起、挂起 TTL。
struct SubChannel {
    std::wstring text;
    DWORD start = 0, dur = 0;
    std::wstring pendText;
    DWORD pendAt = 0;
    int   pendDur = 0;
    bool  pend = false;
};
static SubChannel g_chMain, g_chBark;
#define SUB_MIN_MS 900
#define SUB_PEND_TTL_MS 1200
#define BARK_MIN_MS 600
#define BARK_PEND_TTL_MS 1000
static bool ChShowing(const SubChannel& c, DWORD now);
static void ChApply(SubChannel& c, const std::wstring& t, int ms);
static void ChPush(SubChannel& c, const std::wstring& t, int ms, bool exact);
static void ChPump(SubChannel& c, DWORD now);

// speech/talk/bark 模块（asi_speech.inc；定义在 asi_subtitle.inc 之后）
static void SpeechInit();
static void SpeechCatalogLoad();
static bool SpeechResolve(void* self, void* sound, std::wstring& outText, std::string& outSource);
static int  SpeechDurationMs(void* sound, const std::wstring& text);
static void SpeechPushDirect(const std::wstring& text, void* sound, const char* source, const char* how);
static void GateSetSpeech(const std::wstring& text, bool native, bool hasText, const char* source);
static void GateSetTalk(const char* source);
static void GateSetBark(const char* source);
static unsigned GateToken();
static bool GatePendingSpeech(unsigned token);
static void GateClearToken(unsigned token);
static void GateOnSample(unsigned id, unsigned samples, unsigned rate);
static int    g_subGdi = 0;      // 1 = 字幕用 GDI 直接读 TTF（调试/兜底）
static int    g_subLinger = 1000;   // 音频结束后继续停留的时间（照搬 SC1Subtitle 的 linger，默认 1s）
static int    g_subCanvas = 0;   // 1 = 用引擎画布画字幕（不碰 D3D）
static int    g_unlockDraw = 1;  // 1 = 把绘制挂在 UD3DRenderDevice::Unlock（避开 Uplay 钩的 Present）
static int    g_blit = 1;        // 1 = 接管引擎逐字绘制（把中文换成图集字形），与 render 无关
// 过场视频字幕（binkw32 + SRT，参考 SCSC 的 SC1Subtitle）
static int  g_videoOn = 1;                  // 1 = 接管过场视频字幕
static std::string g_videoDir = "VideoSubs"; // SRT 子目录（相对 SC2Subtitle\）
static int  g_videoPx = 0;                  // 0 = 跟随 sub_px
static int  g_videoBg = -1;                 // -1 = 跟随 sub_bg
static DWORD g_subSetTick = 0;   // 最近一次设定时刻（诊断用）
static int   g_subSpeech = 1;                 // [speech]=true：主框显示关卡文本 speech
static int   g_subSpeechNative = 0;           // [speech_native]=false：把 AEPattern::Speech 原文也镜像到主框
static int   g_subTalk = 1;                   // [talk]=true：主框显示非 bark Talk（查 [SubTitle]；bark 也会查表）
static int   g_subBg = 64;                  // 底色 alpha（0=无底色，255=全黑）
// bark 框：独立字号/底色/停留时间/装饰（旧 talk_* 配置名兼容）
static int   g_barkChannel = 1;
static int   g_barkPx = 0;                  // 0 = 跟随 sub_px
static int   g_barkBg = 64;
static int   g_barkLinger = 500;
static std::wstring g_barkWrap = L"*";
static int   g_crashFull = 0;               // [crash_full]=true：崩溃转储包含完整内存
static int   g_debug = 5;                   // 位掩码：1=日志 4=崩溃转储
static float g_subLineH = 1.2f;             // 行高倍数
static float g_subMaxW = 600.0f;            // 折行宽度（640 空间；sub_width_pct 会覆盖它）
static float g_subWidthPct = 80.0f;          // 字幕框宽 = 屏宽 × 80%（左右各留 10%）
static float g_subYPct = 91.7f;              // 最后一行位置（占屏高百分比；440/480 ≈ 91.7）
static int   g_subPx = 18;                   // 字幕字号（640×480 空间）
static int   g_subMaxLines = 4;              // 最多显示几行
static int   g_subCenter = 1;                // 1=居中
static float g_subBgPadX = 6.0f, g_subBgPadY = 2.0f;                     // >0 = 字幕底色左右/上下内边距

static std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w;
    w.resize(n);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WideToUtf8(const wchar_t* w)
{
    if (!w) return "<null>";
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string s;
    s.resize(n);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    if (!s.empty() && s.back() == '\0') s.pop_back();
    return s;
}

// 把代码地址格式化为 "模块名+0xRVA"（仅诊断日志用；用于定位 hook 调用方）
static void FormatCaller(void* p, char* out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = 0;
    if (!p) { _snprintf(out, cap, "(null)"); out[cap - 1] = 0; return; }
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery(p, &mbi, sizeof(mbi)) && mbi.Type == MEM_IMAGE && mbi.AllocationBase) {
        char name[MAX_PATH] = {0};
        if (GetModuleFileNameA((HMODULE)mbi.AllocationBase, name, MAX_PATH)) {
            const char* base = strrchr(name, '\\');
            base = base ? base + 1 : name;
            _snprintf(out, cap, "%s+0x%lX", base,
                      (unsigned long)((unsigned char*)p - (unsigned char*)mbi.AllocationBase));
            out[cap - 1] = 0;
            return;
        }
    }
    _snprintf(out, cap, "%p", p);
    out[cap - 1] = 0;
}

static void DirOfSelf()
{
    wchar_t buf[MAX_PATH] = {0};
    DWORD n = g_hInst ? GetModuleFileNameW(g_hInst, buf, MAX_PATH) : 0;
    if (n > 0) {
        for (int i = (int)n - 1; i >= 0; --i) {
            if (buf[i] == L'\\' || buf[i] == L'/') { buf[i] = 0; break; }
        }
        lstrcpynW(g_dirW, buf, MAX_PATH);
    } else {
        GetCurrentDirectoryW(MAX_PATH, g_dirW);
    }
    WideCharToMultiByte(CP_ACP, 0, g_dirW, -1, g_dirA, sizeof(g_dirA) - 1, nullptr, nullptr);

    lstrcpynW(g_dataDirW, g_dirW, MAX_PATH);
    lstrcatW(g_dataDirW, L"\\SC2Subtitle");
    WideCharToMultiByte(CP_ACP, 0, g_dataDirW, -1, g_dataDirA, sizeof(g_dataDirA) - 1, nullptr, nullptr);

    wchar_t d[MAX_PATH] = {0};
    lstrcpynW(d, g_dirW, MAX_PATH);
    lstrcatW(d, L"\\dump");
    CreateDirectoryW(d, nullptr);
    lstrcpynW(g_dumpDirW, d, MAX_PATH);
    WideCharToMultiByte(CP_ACP, 0, d, -1, g_dumpDirA, sizeof(g_dumpDirA) - 1, nullptr, nullptr);
}

static bool HasCJK(const wchar_t* w)
{
    if (!w) return false;
    for (; *w; ++w) {
        unsigned c = (unsigned)*w;
        if (c >= 0x2E80 && c <= 0x9FFF) return true;
        if (c >= 0xF900 && c <= 0xFAFF) return true;
        if (c >= 0xFF00 && c <= 0xFFEF) return true;
    }
    return false;
}

static bool Readable(const void* p, size_t n)
{
    if (!p || !n) return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
    size_t off = (size_t)((const unsigned char*)p - (const unsigned char*)mbi.BaseAddress);
    if (off > mbi.RegionSize) return false;
    return mbi.RegionSize - off >= n;
}

// D3D8 设备还活着吗？——设备被销毁后对象内存可能仍在，但 vtable 指针会被清零；
// 直接调用就会变成 call [0+0xCC]（2026-12-03 的实际崩溃：read at 0xCC）。
static bool DeviceUsable(const void* dev)
{
    if (!dev || !Readable(dev, sizeof(void*))) return false;
    const void* vt = *(const void* const*)dev;
    return vt != nullptr && Readable(vt, 0x100);
}

// =====================================================================
// 配置：SC2Subtitle\SC2Subtitle.yaml（key=value，# 后是注释）
// =====================================================================
static bool StrHas(const char* s, const char* sub);   // 定义在 D3D 一节

static int CfgBool(const std::string& v)
{
    return (v == "true" || v == "yes" || v == "on" || atoi(v.c_str()) != 0) ? 1 : 0;
}

static std::string Trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

static void LoadConfig()
{
    char path[MAX_PATH] = {0};
    _snprintf(path, sizeof(path), "%s\\SC2Subtitle.yaml", g_dataDirA);
    FILE* f = fopen(path, "rb");
    if (!f) {
        _snprintf(path, sizeof(path), "%s\\SCPTFont.ini", g_dirA);   // 兼容旧部署
        f = fopen(path, "rb");
    }
    if (!f) { Log("config: none found, using defaults"); return; }

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        size_t h = s.find('#');
        if (h != std::string::npos) s = s.substr(0, h);
        s = Trim(s);
        if (s.empty()) continue;
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string k = Trim(s.substr(0, eq));
        std::string v = Trim(s.substr(eq + 1));
        if (k.empty()) continue;
        if (k.size() >= 2 && k.front() == '[' && k.back() == ']')
            k = Trim(k.substr(1, k.size() - 2));
        if (k.empty()) continue;
        // 固化参数：字体页注入/绘制路径是汉化方案的基础，不允许配置覆盖
        {
            static const char* kLocked[] = {
                "hookmask", "render", "engine_draw", "engine_scale", "offset_x", "offset_y",
                "inject_page", "inject_override", "blit", "inline_draw", "unlock_draw", "ui_space"
            };
            bool locked = false;
            for (int i = 0; i < (int)(sizeof(kLocked) / sizeof(kLocked[0])); ++i)
                if (k == kLocked[i]) { locked = true; break; }
            if (locked) continue;
        }
        if (k == "hookmask") g_hookMask = atoi(v.c_str());
        else if (k == "render") g_render = CfgBool(v);
        else if (k == "debug") { g_debug = atoi(v.c_str()); g_crashEnabled = (g_debug & 4) ? 1 : 0; }
        else if (k == "crash") g_crashEnabled = CfgBool(v);
        else if (k == "crash_full") g_crashFull = CfgBool(v);
        else if (k == "size_scale") g_sizeScale = (float)atof(v.c_str());
        else if (k == "line_height") { g_lineHeight = (float)atof(v.c_str()); g_subLineH = g_lineHeight > 0.0f ? g_lineHeight : 1.0f; }
        else if (k == "font") g_fontFile = v;
        else if (k == "fontface") g_fontFace = v;
        else if (k == "backend") g_backend = (StrHas(v.c_str(), "gdi") && !StrHas(v.c_str(), "atlas")) ? BACKEND_GDI : BACKEND_ATLAS;
        else if (k == "pagedir") { if (!v.empty()) g_pageSub = v; }
        else if (k == "engine_draw") g_engineDraw = CfgBool(v);
        else if (k == "engine_scale") g_engineFit = StrHas(v.c_str(), "fit") ? 1 : 0;
        else if (k == "offset_x") g_offX = (float)atof(v.c_str());
        else if (k == "offset_y") g_offY = (float)atof(v.c_str());
        else if (k == "text_bright") g_textBright = atoi(v.c_str());
        else if (k == "text_gain") { g_textGain = atoi(v.c_str()); if (g_textGain < 0) g_textGain = 0; if (g_textGain > 200) g_textGain = 200; }
        else if (k == "glyph_inset") { g_glyphInset = (float)atof(v.c_str()); if (g_glyphInset < 0.0f) g_glyphInset = 0.0f; if (g_glyphInset > 2.0f) g_glyphInset = 2.0f; }
        else if (k == "font_px") g_fontPx = atoi(v.c_str());
        else if (k == "inject_page") g_injectPage = CfgBool(v);
        else if (k == "subtitle") g_subEnabled = CfgBool(v);
        else if (k == "size") g_subPx = atoi(v.c_str());
        else if (k == "background_transparency") {
            int tr = atoi(v.c_str()); if (tr < 0) tr = 0; if (tr > 100) tr = 100;
            g_subBg = (255 * (100 - tr) + 50) / 100;
        }
        else if (k == "linger") {
            g_subLinger = atoi(v.c_str());
            if (g_subLinger < 0) g_subLinger = 0;
            if (g_subLinger > 10000) g_subLinger = 10000;
        }
        else if (k == "talk") g_subTalk = CfgBool(v);
        else if (k == "speech") g_subSpeech = CfgBool(v);
        else if (k == "speech_native") g_subSpeechNative = CfgBool(v);
        else if (k == "speech_catalog" || k == "speech_catalog_on") g_speechCatalogOn = CfgBool(v);
        else if (k == "bark_channel" || k == "talk_channel") g_barkChannel = CfgBool(v);
        else if (k == "bark_size" || k == "talk_size") g_barkPx = atoi(v.c_str());
        else if (k == "bark_transparency" || k == "talk_transparency") {
            int tr = atoi(v.c_str()); if (tr < 0) tr = 0; if (tr > 100) tr = 100;
            g_barkBg = (255 * (100 - tr) + 50) / 100;
        }
        else if (k == "bark_linger" || k == "talk_linger") {
            g_barkLinger = atoi(v.c_str());
            if (g_barkLinger < 0) g_barkLinger = 0;
            if (g_barkLinger > 5000) g_barkLinger = 5000;
        }
        else if (k == "bark_wrap" || k == "talk_wrap") g_barkWrap = Utf8ToWide(v);
        else if (k == "video") g_videoOn = CfgBool(v);
        else if (k == "video_dir") { if (!v.empty()) g_videoDir = v; }
        else if (k == "video_size") g_videoPx = atoi(v.c_str());
        else if (k == "video_transparency") {
            int tr = atoi(v.c_str()); if (tr < 0) tr = 0; if (tr > 100) tr = 100;
            g_videoBg = (255 * (100 - tr) + 50) / 100;
        }
        else if (k == "video_px") g_videoPx = atoi(v.c_str());
        else if (k == "video_bg") g_videoBg = atoi(v.c_str());
        else if (k == "sub_color") g_subColor = (DWORD)strtoul(v.c_str(), nullptr, 16);
        else if (k == "sub_ms_per_char") g_subMsPerChar = atoi(v.c_str());
        else if (k == "sub_dur_from_sound") g_subUseSoundLen = CfgBool(v);
        else if (k == "sub_sound_len_off") g_subSoundLenOff = (int)strtol(v.c_str(), nullptr, 0);
        else if (k == "sub_bytes_per_sec") g_subBytesPerSec = atoi(v.c_str());
        else if (k == "sub_min_ms") g_subMin = atoi(v.c_str());
        else if (k == "sub_max_ms") g_subMax = atoi(v.c_str());
        else if (k == "sub_gdi") g_subGdi = CfgBool(v);
        else if (k == "sub_canvas") g_subCanvas = CfgBool(v);
        else if (k == "blit") g_blit = CfgBool(v);
        else if (k == "inline_draw") g_inlineDraw = CfgBool(v);
        else if (k == "unlock_draw") g_unlockDraw = CfgBool(v);
        else if (k == "sub_bg") g_subBg = atoi(v.c_str());
        else if (k == "sub_line_height") g_subLineH = (float)atof(v.c_str());
        else if (k == "sub_max_width") g_subMaxW = (float)atof(v.c_str());
        else if (k == "sub_width_pct") g_subWidthPct = (float)atof(v.c_str());
        else if (k == "sub_y_pct") g_subYPct = (float)atof(v.c_str());
        else if (k == "sub_px") g_subPx = atoi(v.c_str());
        else if (k == "sub_max_lines") g_subMaxLines = atoi(v.c_str());
        else if (k == "sub_align") g_subCenter = StrHas(v.c_str(), "left") ? 0 : 1;
        else if (k == "sub_bg_pad_x") g_subBgPadX = (float)atof(v.c_str());
        else if (k == "sub_bg_pad_y") g_subBgPadY = (float)atof(v.c_str());
        else if (k == "text_style") g_textStyle = StrHas(v.c_str(), "add") ? 2 :
            (StrHas(v.c_str(), "alpha") ? 1 : 0);
        else if (k == "ui_space") {
            if (StrHas(v.c_str(), "auto")) g_uiMode = 0;
            else if (StrHas(v.c_str(), "off") || StrHas(v.c_str(), "none")) g_uiMode = 2;
            else {
                int w = 0, h = 0;
                if (sscanf(v.c_str(), "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
                    g_uiW = w; g_uiH = h; g_uiMode = 1;
                }
            }
        }
    }
    fclose(f);
    Log("config: %s (render=%d hookmask=%d debug=%d scale=%.2f font=%s face=%s backend=%s pages=%s ui_space=%s)",
        path, g_render, g_hookMask, g_debug, g_sizeScale,
        g_fontFile.c_str(), g_fontFace.empty() ? "(auto)" : g_fontFace.c_str(),
        g_backend == BACKEND_ATLAS ? "atlas" : "gdi", g_pageSub.c_str(),
        g_uiMode == 0 ? "auto" : (g_uiMode == 2 ? "off" : "fixed"));
}

