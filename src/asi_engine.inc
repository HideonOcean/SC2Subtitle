// ---- Engine 文本钩子与 UFont/DXT3 注入 ----

// =====================================================================
// Engine.dll
// =====================================================================
typedef void (__cdecl *WrappedPrint_t)
    (void* canvas, int style, int* xl, int* yl, void* font, int flag, const wchar_t* text);
typedef void (__attribute__((thiscall)) *ClippedPrint_t)
    (void* canvas, void* font, float sx, float sy, int flag, const wchar_t* text);
typedef void (__attribute__((thiscall)) *TextSize_t)
    (void* canvas, const wchar_t* text, float* xl, float* yl);
typedef void (__attribute__((thiscall)) *ClippedStrLen_t)
    (void* canvas, void* font, float sx, float sy, int* xl, int* yl, const wchar_t* text);
typedef wchar_t (__attribute__((thiscall)) *RemapChar_t)(void* font, wchar_t ch);
// UTexture 扩容/重传（Engine.dll 导出；2026-12-15 反汇编确认）
typedef void  (__attribute__((thiscall)) *TexInit_t)(void* tex, int usize, int vsize);
typedef void  (__attribute__((thiscall)) *TexDestroy_t)(void* tex);
typedef void* (__attribute__((thiscall)) *TexGetRI_t)(void* tex);
typedef double (__attribute__((thiscall)) *TexGetTime_t)(void* tex);
typedef void (__attribute__((thiscall)) *TexSetTime_t)(void* tex, double t);
static TexInit_t g_texInit = nullptr;
static TexDestroy_t g_texDestroy = nullptr;
static TexGetRI_t g_texGetRI = nullptr;
static TexGetTime_t g_texGetTime = nullptr;
static TexSetTime_t g_texSetTime = nullptr;
// FStaticTexture 构造函数（Engine.dll 导出）：void* ctor(void* self, UTexture*)
typedef void* (__attribute__((thiscall)) *FStaticCtor_t)(void* self, void* tex);
static FStaticCtor_t g_fstCtor = nullptr;

// 游戏自己替换了 GMalloc（Core.dll 导出 ?GMalloc@@3PAVFMalloc@@A，对象在 SplinterCell2.exe .data，
// 其 Free 为 exe+0x2DB0）。本插件写进 UFont/FFontPage 的替换缓冲区（chars / ents / buckets）
// 在退出 UObject::PurgeGarbage 时会被引擎用该 FMalloc 释放；若用 MinGW new 分配（不同堆区间），
// GMalloc::Free 查区域表失败 → SplinterCell2.exe+0x2DEA 崩溃（2026-12-18 已证实）。
// 因此这些缓冲区必须经 GMalloc vtable[0] Malloc(size, tag) 分配，让引擎可安全 Free。
//
// ⚠ v1.2.5 的 GameMalloc 失败原因（2026-12-18 11:43 日志）：Core.dll 导出的
// ?GMalloc@@3PAVFMalloc@@A 是一个**指针变量**。启动早期它指向 Core.dll 自带的占位 FMalloc
// （vtable 指向 `xor eax,eax; ret 8` 之类的空桩，Malloc 恒返回 0）；随后 SplinterCell2.exe
// 才把它改写成自己的自定义 FMalloc（运行时 0x1068B420，vtable 0x10680AA8）。所以必须
// **每次调用都重新读取该变量**，不能缓存 InitThread 时取到的占位对象（否则注入必失败：
// "GMalloc chars failed" → UFont 未改写 → 引擎按原版度量排版、HookBlitText 却按图集画中文 → 错位）。
typedef void* (__attribute__((thiscall)) *FmallocMalloc_t)(void* self, unsigned int size, const wchar_t* tag);
static void** g_gmallocSlot = nullptr;
static void* GameMalloc(size_t size)
{
    if (!size) return nullptr;
    if (!g_gmallocSlot) {
        HMODULE core = GetModuleHandleA("Core.dll");
        if (core) g_gmallocSlot = (void**)GetProcAddress(core, "?GMalloc@@3PAVFMalloc@@A");
    }
    void* gm = g_gmallocSlot ? *g_gmallocSlot : nullptr;
    if (!gm || !Readable(gm, 4)) return nullptr;
    if (gm != g_gmalloc) {
        Log("GMalloc: object %p -> %p", g_gmalloc, gm);
        g_gmalloc = gm;
    }
    void** vt = *(void***)gm;
    if (!vt || !Readable(vt, 4)) return nullptr;
    FmallocMalloc_t fn = (FmallocMalloc_t)vt[0];
    if (!fn) return nullptr;
    return fn(gm, (unsigned)size, L"SC2Subtitle");
}
static void* g_renderDev = nullptr;
// 注：UD3DRenderDevice+0x1C 不是 D3D8 设备指针（实测是 0x40004040 之类的标志位），
// 不要再从它取设备；设备统一用 FindDevice()（+0x4694）或本帧 Unlock/Present 留下的 g_lastDev。
static RemapChar_t g_remapChar = nullptr;
// UCanvas::DrawTileStretched(Material*, float XL, float YL, float U, float V) —— 在 CurX/CurY 处画
typedef void (__attribute__((thiscall)) *DrawTileStretched_t)
    (void* canvas, void* material, float xl, float yl, float u, float v);
static DrawTileStretched_t g_origTileStretch = nullptr;
// UCanvas::WrapStringToArray(const wchar_t* Text, TArray<FString>& Out, float MaxWidth, UFont*, wchar_t)
typedef void (__attribute__((thiscall)) *WrapStringToArray_t)
    (void* canvas, const wchar_t* text, void* outArray, float maxW, void* font, wchar_t brk);

static WrappedPrint_t g_origWrapped = nullptr;
static ClippedPrint_t g_origClipped = nullptr;
static TextSize_t g_origTextSize = nullptr;
static ClippedStrLen_t g_origClippedStrLen = nullptr;
static WrapStringToArray_t g_origWrap = nullptr;

// 引擎 TArray 布局（只读判断用；我们不再自己分配）
struct UeTArray { void* Data; int Num; int Max; };

static const int FONT_CPP = 0x2C, FONT_PAGES = 0x30, FONT_PAGENUM = 0x34;
static const int PAGE_SIZE = 0x10, FC_SIZE = 0x10;
static const int CV_FONT = 0x48, CV_SPACEX = 0x4C, CV_SPACEY = 0x50;
static const int CV_ORGX = 0x54, CV_ORGY = 0x58, CV_CLIPX = 0x5C, CV_CLIPY = 0x60;
static const int CV_CURX = 0x64, CV_CURY = 0x68, CV_STYLE = 0x70, CV_CURYL = 0x74;
static const int CV_COLOR = 0x78;
// m_fPixelUpDrawing：逐像素滚动裁剪系数（ECommunicationBox.PixelScrollText 用）。
// 引擎 FUN_104458A0 拿它按比例裁剪字形高度：1=整字，0~1=只留下半，<0=只留上半。
static const int CV_PIXELUP = 0xB0;

static bool FontGlyphInfo(void* font, wchar_t ch, int* usize, int* vsize, int* code)
{
    if (!font || !g_remapChar || !Readable(font, 0x40)) return false;
    unsigned char* f = (unsigned char*)font;
    int cpp = *(int*)(f + FONT_CPP);
    int num = *(int*)(f + FONT_PAGENUM);
    void* pages = *(void**)(f + FONT_PAGES);
    if (cpp <= 0 || cpp > 4096 || num <= 0 || num > 256) return false;
    if (!Readable(pages, (size_t)num * PAGE_SIZE)) return false;
    int idx = (int)g_remapChar(font, ch);
    if (idx < 0 || idx >= cpp * num) return false;
    int pi = idx / cpp, oi = idx % cpp;
    unsigned char* page = (unsigned char*)pages + pi * PAGE_SIZE;
    void* chars = *(void**)(page + 4);
    int cnt = *(int*)(page + 8);
    if (cnt < 0 || cnt > 65536 || oi >= cnt) return false;
    if (!Readable(chars, (size_t)cnt * FC_SIZE)) return false;
    unsigned char* fc = (unsigned char*)chars + oi * FC_SIZE;
    *usize = *(int*)(fc + 8);
    *vsize = *(int*)(fc + 0xC);
    *code = idx;
    return true;
}

// 引擎字体的字形高 → 实际绘制像素高
static int PickPx(void* font)
{
    int u = 0, v = 0, code = 0;
    int base = 16;
    if (font && FontGlyphInfo(font, L'A', &u, &v, &code) && v > 0) base = v;
    // 点阵字体只能在设计字号上保持锐利（常盘殿宋 16 就是为 16px 设计的）。
    // font_px 给一个上限：引擎的 18px 正文会落到 16px 图集上 1:1 绘制，
    // 行高（Characters.VSize）也一起变 16，引擎排版/框高同步跟着改。
    if (g_fontPx > 0 && base > g_fontPx) base = g_fontPx;
    int out = (int)((float)base * g_sizeScale + 0.5f);
    if (out < 8) out = 8;
    if (out > 96) out = 96;
    return out;
}

static float LineHeight(int px) { return (float)px * g_lineHeight; }

// =====================================================================
// UFont 注入：运行期改写 remap 表与 Characters，让引擎自己排版/绘制
//   - 只改内存，不碰 .u；ASCII 保留原字形，CJK 追加在 Characters 末尾
//   - 字体页同步换成 DXT3 图集（见下）
// =====================================================================
static std::unordered_map<void*, bool> g_fontPatched;

// =====================================================================
// 字体页替换：UTexture::Init(2048,512) + DXT3 图集
//   页文件由 script/scpt_font/gen_inject_pages.py 生成：
//     <数据目录>\pages\<Font>.dxt3   2048×512 DXT3（白 RGB + 4bit alpha）
//     <数据目录>\pages\<Font>.tsv    cp x y w h adv
//   Font 由原字体 'A' 的 VSize/USize 识别（EText 14 / EHUD 12 / ETitle 18,A=8 / TitleBold 18,A=6）。
// =====================================================================
struct InjectGlyph { unsigned cp; int x, y, w, h, adv; };

static bool ReadWholeFile(const char* path, std::vector<unsigned char>& out)
{
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return false; }
    out.resize((size_t)n);
    size_t got = fread(out.data(), 1, (size_t)n, f);
    fclose(f);
    return got == (size_t)n;
}

static const char* InjectFontName(void* font, int* outV)
{
    int u = 0, v = 0, code = 0;
    bool hasA = FontGlyphInfo(font, L'A', &u, &v, &code);
    if (outV) *outV = v;
    // 首选 UObject::GetName。官英里 ETitleFont/ETitleBoldFont 的 'A' 度量几乎一样
    // （VSize 都是 18，USize 14/15），旧规则 `USize<=6 => Bold` 会把两套都认成
    // ETitleFont；而两套页的字形排布不同（'0' 在 x=169 vs 164），ETitleBoldFont
    // 采样 ETitleFont 页就会把 HUD 计时器数字画成错位笔画。
    if (g_getName && Readable(font, 0x40)) {
        const wchar_t* n = g_getName(font);
        if (n) {
            std::wstring w(n);
            if (w.find(L"ETitleBoldFont") != std::wstring::npos) return "ETitleBoldFont";
            if (w.find(L"ETitleFont") != std::wstring::npos) return "ETitleFont";
            if (w.find(L"ETextFont") != std::wstring::npos) return "ETextFont";
            if (w.find(L"EHUDFont") != std::wstring::npos) return "EHUDFont";
            if (w.find(L"Verdana") != std::wstring::npos || w.find(L"SmallFont") != std::wstring::npos)
                return nullptr;                    // 其它字体不注入（走原版页）
        }
    }
    if (!hasA) return nullptr;
    if (v == 14) return "ETextFont";
    if (v == 12) return "EHUDFont";
    if (v == 18) {
        if (u >= 15) return "ETitleBoldFont";      // 官英：Bold 'A' USize=15，Title=14
        return "ETitleFont";
    }
    return nullptr;
}

static bool TryInjectFont(void* font, unsigned char* page0)
{
    if (!g_injectPage || !g_texInit) return false;
    int baseV = 0;
    const char* name = InjectFontName(font, &baseV);
    if (!name) { Log("INJECT: unknown font (A VSize=%d)", baseV); return false; }
    if (g_getName && Readable(font, 0x40)) {
        const wchar_t* on = g_getName(font);
        Log("INJECT font=%p UObject=%s -> %s", font, on ? WideToUtf8(on).c_str() : "(?)", name);
    }

    char tsv[MAX_PATH], pg[MAX_PATH];
    _snprintf(tsv, sizeof(tsv), "%s\\%s\\%s.tsv", g_dataDirA, g_pageSub.c_str(), name);
    _snprintf(pg, sizeof(pg), "%s\\%s\\%s.dxt3", g_dataDirA, g_pageSub.c_str(), name);
    tsv[sizeof(tsv) - 1] = 0; pg[sizeof(pg) - 1] = 0;

    std::vector<unsigned char> pixels;
    if (!ReadWholeFile(pg, pixels) || pixels.size() != (size_t)kAtlasW * kAtlasH) {
        Log("INJECT: bad page %s (%u bytes)", pg, (unsigned)pixels.size());
        return false;
    }
    FILE* f = fopen(tsv, "rb");
    if (!f) { Log("INJECT: no tsv %s", tsv); return false; }
    std::vector<InjectGlyph> gs;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == 0) continue;
        InjectGlyph g;
        if (sscanf(line, "%x\t%d\t%d\t%d\t%d\t%d", &g.cp, &g.x, &g.y, &g.w, &g.h, &g.adv) == 6)
            gs.push_back(g);
    }
    fclose(f);
    if (gs.size() < 100) { Log("INJECT: tsv too small %d", (int)gs.size()); return false; }

    void* tex = *(void**)(page0 + 0);
    if (!tex || !Readable(tex, 0xC0)) { Log("INJECT: bad texture %p", tex); return false; }
    int origW = *(int*)((unsigned char*)tex + 0x58);
    int origH = *(int*)((unsigned char*)tex + 0x5C);
    int origFmt = *(unsigned char*)((unsigned char*)tex + 0x4C);
    Log("INJECT orig tex=%p %dx%d fmt=%d", tex, origW, origH, origFmt);

    // 原版 Characters（0..onum-1，字码=索引的旧格式），注入后要保持不变，
    // 让拉丁/数字/原版符号继续用原版字形（指向图集左上保留的原版页区域）。
    int onum = *(int*)(page0 + 8);
    void* ochars = *(void**)(page0 + 4);
    if (onum < 0 || onum > 2048 || (onum > 0 && !Readable(ochars, (size_t)onum * FC_SIZE))) {
        Log("INJECT: bad original chars ptr=%p n=%d", ochars, onum);
        return false;
    }
    // 原版页已离线嵌入 .p8 图集左上（原索引原样保留），运行期不再解码。
    if (origW > kPageW || origH > kPageH)
        Log("INJECT: warning original page %dx%d exceeds reserved %dx%d", origW, origH, kPageW, kPageH);
    else
        Log("INJECT page reserved %dx%d (offline in .dxt3)", origW, origH);

    int totalGlyphs = onum + (int)gs.size();
    if (totalGlyphs > 4096) { Log("INJECT: too many glyphs %d", totalGlyphs); return false; }
    // 先写好 UFont 的数据，再动贴图；贴图失败就整体回退（不写字体字段）
    // 缓冲区必须用引擎 GMalloc 分配（退出时引擎会以 GMalloc->Free 释放）
    unsigned char* chars = (unsigned char*)GameMalloc((size_t)totalGlyphs * FC_SIZE);
    if (!chars) { Log("INJECT: GMalloc chars failed (%u bytes)", (unsigned)(totalGlyphs * FC_SIZE)); return false; }
    memset(chars, 0, (size_t)totalGlyphs * FC_SIZE);
    if (onum) memcpy(chars, ochars, (size_t)onum * FC_SIZE);
    for (size_t i = 0; i < gs.size(); ++i) {
        unsigned char* fc = chars + (onum + i) * FC_SIZE;
        *(int*)(fc + 0) = gs[i].x;
        *(int*)(fc + 4) = gs[i].y;
        *(int*)(fc + 8) = gs[i].adv;
        *(int*)(fc + 12) = gs[i].h;
    }
    int nb = 1024;
    while (nb < totalGlyphs * 2) nb <<= 1;
    unsigned char* ents = (unsigned char*)GameMalloc((size_t)totalGlyphs * 8);
    int* buckets = (int*)GameMalloc((size_t)nb * sizeof(int));
    if (!ents || !buckets) { Log("INJECT: GMalloc ents/buckets failed"); return false; }
    memset(ents, 0, (size_t)totalGlyphs * 8);
    for (int i = 0; i < nb; ++i) buckets[i] = -1;
    int entIdx = 0;
    // 原版：字码 cp(0..onum-1) -> 原版字形索引 cp
    for (int cp = 0; cp < onum; ++cp, ++entIdx) {
        unsigned char* e = ents + entIdx * 8;
        int b = cp & (nb - 1);
        *(int*)(e + 0) = buckets[b];
        *(unsigned short*)(e + 4) = (unsigned short)cp;
        *(unsigned short*)(e + 6) = (unsigned short)cp;
        buckets[b] = entIdx;
    }
    // CJK：cp -> onum+i
    for (size_t i = 0; i < gs.size(); ++i, ++entIdx) {
        unsigned char* e = ents + entIdx * 8;
        int b = (int)(gs[i].cp & (unsigned)(nb - 1));
        *(int*)(e + 0) = buckets[b];
        *(unsigned short*)(e + 4) = (unsigned short)gs[i].cp;
        *(unsigned short*)(e + 6) = (unsigned short)(onum + i);
        buckets[b] = entIdx;
    }

    // 贴图：保持原 Format(DXT3=7) 不变，Init(2048×512)，填 1MB DXT3 图集。
    // 拉丁/符号用原版页（重编码 DXT3），CJK 用白块+alpha 的 DXT3 cell。
    g_texInit(tex, kAtlasW, kAtlasH);
    void* mips = *(void**)((unsigned char*)tex + 0xB0);
    void* data = mips ? *(void**)((unsigned char*)mips + 0x1C) : nullptr;
    int num = mips ? *(int*)((unsigned char*)mips + 0x20) : 0;
    if (!data || num < (int)pixels.size()) {
        Log("INJECT: mip not ready data=%p num=%d need=%u fmt=%d", data, num, (unsigned)pixels.size(), origFmt);
        return false;
    }
    memcpy(data, pixels.data(), pixels.size());
    // 不再调 UD3DRenderDevice::FlushResource：v7 已证明它的 cache id 不对应 D3DDrv 的
    // FStaticTexture 缓存（调用无效果），而它会在绘制中途碰 D3DDrv 的资源表，徒增风险。
    // 这里只刷新 LastUpdateTime + bRealtimeChanged；真正的采样由 SetTexture 钩子替换。
    void* fst = *(void**)((unsigned char*)tex + 0xC0);
    if (g_texGetTime && g_texSetTime) {
        double t = g_texGetTime(tex);
        g_texSetTime(tex, t + 1.0);
    }
    *(unsigned int*)((unsigned char*)tex + 0x90) |= 0x40;
    Log("INJECT refresh tex=%p fmt=%d size=%dx%d mips=%p/%d fst=%p", tex,
        *(unsigned char*)((unsigned char*)tex + 0x4C),
        *(int*)((unsigned char*)tex + 0x58), *(int*)((unsigned char*)tex + 0x5C), mips, num, fst);

    // 写 UFont：所有字形都落在第 0 页
    unsigned char* ff = (unsigned char*)font;
    *(int*)(ff + FONT_CPP) = 4096;
    *(void**)(ff + 0x3C) = ents;
    *(void**)(ff + 0x48) = (void*)buckets;
    *(int*)(ff + 0x4C) = nb;
    *(int*)(ff + 0x50) = 1;
    *(void**)(page0 + 4) = chars;
    *(int*)(page0 + 8) = totalGlyphs;
    *(int*)(page0 + 12) = totalGlyphs;
    g_injectedFonts[font] = true;
    Log("INJECT OK font=%p (%s) orig=%d cjk=%d total=%d page=%s", font, name, onum, (int)gs.size(), totalGlyphs, pg);
    return true;
}

static void PatchFont(void* font)
{
    if (!font || !Readable(font, 0x60)) return;
    if (g_fontPatched.find(font) != g_fontPatched.end()) return;
    g_fontPatched[font] = true;                       // 失败也不反复尝试

    unsigned char* f = (unsigned char*)font;
    void* pages = *(void**)(f + FONT_PAGES);
    int npages = *(int*)(f + FONT_PAGENUM);
    if (npages < 1 || !pages || !Readable(pages, PAGE_SIZE)) { Log("FONT PATCH: bad pages %p", font); return; }

    unsigned char* page0 = (unsigned char*)pages;
    if (TryInjectFont(font, page0)) return;
    void* origChars = *(void**)(page0 + 4);
    int origCount = *(int*)(page0 + 8);
    if (origCount < 0) origCount = 0;
    if (origCount > 2048) origCount = 2048;
    if (origChars && !Readable(origChars, (size_t)origCount * FC_SIZE)) origChars = nullptr;

    int px = PickPx(font);
    AtlasPage* a = GetAtlasForPx(px);
    if (!a) { Log("FONT PATCH: no atlas for font %p px=%d", font, px); return; }
    float sc = (float)px / (float)a->px;

    // 1) Characters：原 0..origCount-1 原样保留，中文追加在后面
    std::vector<std::pair<unsigned, const AtlasGlyph*> > cps;
    for (std::unordered_map<unsigned, AtlasGlyph>::const_iterator it = a->glyphs.begin(); it != a->glyphs.end(); ++it)
        if (it->first >= 0x100) cps.push_back(std::make_pair(it->first, &it->second));
    std::sort(cps.begin(), cps.end(),
              [](const std::pair<unsigned, const AtlasGlyph*>& x,
                 const std::pair<unsigned, const AtlasGlyph*>& y) { return x.first < y.first; });

    int nTotal = origCount + (int)cps.size();
    if (nTotal > 6000) { Log("FONT PATCH: too many chars %d", nTotal); return; }

    unsigned char* chars = (unsigned char*)GameMalloc((size_t)nTotal * FC_SIZE);
    if (!chars) { Log("FONT PATCH: GMalloc chars failed"); return; }
    memset(chars, 0, (size_t)nTotal * FC_SIZE);
    if (origChars) memcpy(chars, origChars, (size_t)origCount * FC_SIZE);

    // ⚠ 不要改写 ASCII 的 USize：引擎画纯英文串用的是原字体字形，改了宽度会让英文
    // 间距错乱（2026-11-26 实测“英文显示不正常”）。排版/绘制同源改为在绘制端读引擎的
    // USize（见 DrawCmd::font + EngineAdvance）。
    for (size_t i = 0; i < cps.size(); ++i) {
        const AtlasGlyph& g = *cps[i].second;
        unsigned char* fc = chars + (size_t)(origCount + i) * FC_SIZE;
        int adv = (int)(g.adv * sc + 0.5f); if (adv < 1) adv = 1;
        *(int*)(fc + 0) = 0;          // StartU
        *(int*)(fc + 4) = 1;          // StartV
        *(int*)(fc + 8) = adv;        // USize = 前进量（引擎的笔位前进靠它）
        *(int*)(fc + 12) = px;        // VSize = 固定行高（原版字体每个字也是同一高度）
    }

    // 2) remap 哈希表：ASCII 用原字形下标，中文用追加段
    struct MapEnt { unsigned cp; int glyph; };
    std::vector<MapEnt> maps;
    if (g_remapChar) {
        for (unsigned cp = 0x20; cp < 0x7F; ++cp) {
            wchar_t g = g_remapChar(font, (wchar_t)cp);
            if ((unsigned)g < (unsigned)origCount) { MapEnt m; m.cp = cp; m.glyph = (int)g; maps.push_back(m); }
        }
    }
    for (size_t i = 0; i < cps.size(); ++i) {
        MapEnt m; m.cp = cps[i].first; m.glyph = origCount + (int)i;
        maps.push_back(m);
    }
    if (maps.empty()) return;

    int nb = 1024;
    while (nb < (int)maps.size() * 2) nb <<= 1;
    unsigned char* ents = (unsigned char*)GameMalloc((size_t)maps.size() * 8);
    int* buckets = (int*)GameMalloc((size_t)nb * sizeof(int));
    if (!ents || !buckets) { Log("FONT PATCH: GMalloc ents/buckets failed"); return; }
    memset(ents, 0, (size_t)maps.size() * 8);
    for (int i = 0; i < nb; ++i) buckets[i] = -1;
    for (size_t i = 0; i < maps.size(); ++i) {
        unsigned char* e = ents + i * 8;
        int b = (int)(maps[i].cp & (unsigned)(nb - 1));
        *(int*)(e + 0) = buckets[b];
        *(unsigned short*)(e + 4) = (unsigned short)maps[i].cp;
        *(unsigned short*)(e + 6) = (unsigned short)maps[i].glyph;
        buckets[b] = (int)i;
    }

    // 3) 写回 UFont / 页（字段偏移来自 FUN_104458A0 的反编译）
    *(int*)(f + FONT_CPP) = 4096;              // 所有下标都落在第 0 页
    *(void**)(f + 0x3C) = ents;
    *(void**)(f + 0x48) = (void*)buckets;
    *(int*)(f + 0x4C) = nb;                    // 桶数；索引 = cp & (nb-1)
    *(int*)(f + 0x50) = 1;
    *(void**)(page0 + 4) = chars;
    *(int*)(page0 + 8) = nTotal;

    Log("FONT PATCH font=%p px=%d orig=%d total=%d maps=%d buckets=%d (texture untouched)",
        font, px, origCount, nTotal, (int)maps.size(), nb);
}

// =====================================================================
// 阶段 B：接管引擎的逐字绘制 FUN_104458A0（Engine.dll RVA 0x1458A0，__cdecl 5 参数）
//   - 排版仍由引擎完成（阶段 A 已把度量换掉），这里只把“字形”换成我们的图集
//   - 只处理含中文的行，其余原样交给引擎
// =====================================================================
// 引擎真正的签名（Ghidra：UCanvas::ClippedPrint 压 11 个参数）：
//   (UCanvas*, UFont*, int x, int y, const wchar_t* text,
//    float R, float G, float B, float A, int bClip, int bAmpersand)
// 颜色是 Canvas.DrawColor 的四个字节 /255（见 ClippedPrint_10442ca0.c）。
// ⚠ 代理时必须把 11 个参数原样转发：以前只转发 5 个，引擎读到的颜色/裁剪参数全是
// 我们栈上的垃圾值 —— 那会让“交回引擎画”的英文用错颜色（也可能让裁剪失效）。
typedef int (__cdecl *BlitText_t)(void* canvas, void* font, int x, int y, const wchar_t* text,
                                  float cR, float cG, float cB, float cA, int bClip, int bAmp);
static BlitText_t g_origBlit = nullptr;
static IDirect3DDevice8* FindDevice(void* self);   // 定义在 D3D 一节

static int __cdecl HookBlitText(void* canvas, void* font, int x, int y, const wchar_t* text,
                                float cR, float cG, float cB, float cA, int bClip, int bAmp)
{
    // 注入字体：引擎自己采样 DXT3 页，这里只把绘制交回引擎。
    if (font && g_injectedFonts.find(font) != g_injectedFonts.end())
        return g_origBlit ? g_origBlit(canvas, font, x, y, text, cR, cG, cB, cA, bClip, bAmp) : 0;
    if (!(g_render || g_blit) || !g_fontReady || !canvas || !text || !HasCJK(text) || !g_origBlit) {
        // 诊断：把「交回引擎画」的纯英文串的颜色也打出来，用来判定引擎是否真的按
        // DrawColor 给字形上色（若英文的颜色值和我们一样、屏幕却更亮，就说明引擎
        // 不把 DrawColor 乘到字形 RGB 上）。
        return g_origBlit ? g_origBlit(canvas, font, x, y, text, cR, cG, cB, cA, bClip, bAmp) : 0;
    }

    unsigned char* c = (unsigned char*)canvas;
    float orgX = *(float*)(c + CV_ORGX), orgY = *(float*)(c + CV_ORGY);
    float clipX = *(float*)(c + CV_CLIPX), clipY = *(float*)(c + CV_CLIPY);
    float spaceX = *(float*)(c + CV_SPACEX);
    DWORD color = *(DWORD*)(c + CV_COLOR);
    int px = PickPx(font);
    NoteCanvas(clipX, clipY);

    // 引擎的笔位前进 = 字形的 USize + Canvas.SpaceX；我们必须用同一个公式，
    // 否则每多一个字就少 spaceX 像素，整行会越画越“缩”，看起来就是错位。
    int n = (int)wcslen(text);
    AtlasPage* a = GetAtlasForPx(px);
    float sc = (a && a->px) ? (float)px / (float)a->px : 1.0f;
    float pen = 0.0f;
    for (int i = 0; i < n; ++i) {
        // 与引擎同源：能用 Characters[].USize 就用它（排版/断句用的就是这组宽度），
        // 拿不到才退回图集 advance。英文串的 USize 来自原字体，不能改。
        int u = 0, v = 0, code = 0;
        if (FontGlyphInfo(font, text[i], &u, &v, &code) && u > 0) {
            pen += (float)u + spaceX;
        } else if (a) {
            auto it = a->glyphs.find((unsigned)text[i]);
            pen += (it != a->glyphs.end() ? it->second.adv * sc : 0.0f) + spaceX;
        } else {
            pen += spaceX;
        }
    }
    int w = (int)(pen + 0.5f);

    // ---- 裁剪矩形（画布坐标）----
    // 横向：引擎按 0..ClipX 裁（ClippedPrint/ClippedStrLen 用的是临时画布，clip 就是文本框）。
    // 纵向：引擎在 FUN_104458A0 里用 Canvas.m_fPixelUpDrawing(+0xB0, 我们的“Zoom”) 做
    //      逐像素滚动裁剪——ECommunicationBox.PixelScrollText 就是靠它把滚出/滚入的那一行
    //      只露出一部分的。以前我们没实现这个，整行照画 ⇒ 上下溢出文本框。
    //      Zoom >= 1 : 整行
    //      0<=Z<1    : 只保留 (Y+VSize*Z, Y+VSize)  —— 行向上滚出
    //      Z<0       : 只保留 (Y, Y+VSize*(1+Z))    —— 行自下滚入
    float zoom = *(float*)(c + CV_PIXELUP);
    // 裁剪带是相对“这一行的 Y”算的（引擎：Y+VSize·Z ～ Y+VSize·(1+Z)），不是相对 OrgY。
    float yCmd = orgY + (float)y;
    // 裁剪框各外扩 1px：引擎给的是整数裁剪，字形四边形有亚像素偏移，
    // 恰好压边时会被严格比较判成“全在框外”，表现为文字整行闪一下（通信框逐像素滚动时最明显）。
    float bx0 = orgX - 1.0f;
    float bx1 = orgX + clipX + 1.0f;
    float by0 = orgY - 1.0f;
    float by1 = orgY + clipY + 1.0f;
    if (zoom < 1.0f) {                        // 引擎：Zoom >= 1 视为整字不裁
        float zt = zoom > 0.0f ? zoom : 0.0f;
        float zb = zoom < 0.0f ? zoom : 0.0f;
        float top = yCmd + (float)px * zt;
        float bot = yCmd + (float)px * (1.0f + zb);
        if (top > by0) by0 = top;
        if (bot < by1) by1 = bot;
        if (by1 <= by0) {
            return w;                         // 整行都在框外：不画，但仍要推进光标
        }
    }

    // 逐串记录引擎此刻的混合方式：文字是在引擎 2D 绘制过程里被调用的，这里读到的
    // DESTBLEND 才是“引擎画这段字”用的（Present 时已被恢复，读不到）。
    bool additive = (g_textStyle == 2);
    // ⚠ 设备可能在切分辨率/关卡切换时被销毁，而这里拿的是“上一帧 Present 留下的”指针。
    // 先用 DeviceUsable 验一次，避免 call [null+0xCC] 崩溃。
    if (!DeviceUsable(g_lastDev)) g_lastDev = nullptr;
    if (g_textStyle == 0 && g_lastDev) {
        DWORD ab = 0, db = 0;
        g_lastDev->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
        g_lastDev->GetRenderState(D3DRS_DESTBLEND, &db);
        additive = (ab != 0) && (db == 2 /*D3DBLEND_ONE*/);
    }

    {
        DrawCmd dc;
        dc.text = std::wstring(text);
        dc.x = orgX + (float)x; dc.y = orgY + (float)y;
        dc.color = GainColor(BrightenColor(color, g_textBright), g_textGain);
        dc.px = px;
        dc.clipL = bx0; dc.clipT = by0; dc.clipR = bx1; dc.clipB = by1;
        dc.font = font; dc.additive = additive; dc.center = false;
        dc.gdiOnly = false; dc.plate = false; dc.w = dc.h = 0.0f;
        if (g_inlineDraw && DeviceUsable(g_lastDev)) DrawCmdNow(g_lastDev, dc);
        else QueueText(px, dc.text, dc.x, dc.y, dc.color, bx0, by0, bx1, by1, font, additive);
    }
    return w;                                  // 引擎用它做光标推进
}

// =====================================================================
// 文本钩子
// =====================================================================
static void __cdecl HookWrappedPrint
    (void* canvas, int style, int* xl, int* yl, void* font, int flag, const wchar_t* text)
{
    if (g_engineDraw) {
        PatchFont(font);
        if (g_origWrapped) g_origWrapped(canvas, style, xl, yl, font, flag, text);
        return;
    }
    if (!g_render || !g_fontReady || !text || !canvas || !HasCJK(text)) {
        if (g_origWrapped) g_origWrapped(canvas, style, xl, yl, font, flag, text);
        return;
    }
    unsigned char* c = (unsigned char*)canvas;
    float orgX = *(float*)(c + CV_ORGX), orgY = *(float*)(c + CV_ORGY);
    float clipX = *(float*)(c + CV_CLIPX);
    float spaceX = *(float*)(c + CV_SPACEX), spaceY = *(float*)(c + CV_SPACEY);
    float curX = *(float*)(c + CV_CURX), curY = *(float*)(c + CV_CURY);
    DWORD color = *(DWORD*)(c + CV_COLOR);
    int px = PickPx(font);
    NoteCanvas(clipX, *(float*)(c + CV_CLIPY));
    if (g_diagLeft > 0) {
        --g_diagLeft;
        Log("WP canvas=%p org=%.0f,%.0f cur=%.0f,%.0f clip=%.0f,%.0f space=%.1f,%.1f zoom=%.3f flag=%d px=%d text=\"%s\"",
            canvas, orgX, orgY, curX, curY, clipX, *(float*)(c + CV_CLIPY),
            spaceX, spaceY, *(float*)(c + 0xB0), flag, px, WideToUtf8(text).c_str());
    }

    std::vector<std::wstring> lines;
    SplitLines(text, clipX - spaceX, px, spaceX, lines);

    float lh = LineHeight(px) + spaceY;
    float clipY = *(float*)(c + CV_CLIPY);
    float y = curY, maxW = 0.0f;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) { y += lh; continue; }
        float w = (float)MeasureWidth(lines[i].c_str(), lines[i].size(), px)
                + spaceX * (float)lines[i].size();
        float x = curX + (flag ? (clipX - w) * 0.5f : 0.0f);
        if (y < clipY) QueueText(px, lines[i], orgX + x, orgY + y, color);   // 垂直裁剪同引擎
        y += lh;
        if (w > maxW) maxW = w;
    }
    *(float*)(c + CV_CURX) = 0.0f;
    *(float*)(c + CV_CURY) = y;
    if (xl) *xl = (int)maxW;
    if (yl) *yl = (int)(y - curY);
}

static void __attribute__((thiscall)) HookClippedPrint
    (void* canvas, void* font, float sx, float sy, int flag, const wchar_t* text)
{
    if (g_engineDraw) {
        PatchFont(font);
        if (g_origClipped) g_origClipped(canvas, font, sx, sy, flag, text);
        return;
    }
    if (!g_render || !g_fontReady || !text || !canvas || !HasCJK(text)) {
        if (g_origClipped) g_origClipped(canvas, font, sx, sy, flag, text);
        return;
    }
    unsigned char* c = (unsigned char*)canvas;
    float orgX = *(float*)(c + CV_ORGX), orgY = *(float*)(c + CV_ORGY);
    float curX = *(float*)(c + CV_CURX), curY = *(float*)(c + CV_CURY);
    DWORD color = *(DWORD*)(c + CV_COLOR);
    int px = PickPx(font);
    NoteCanvas(*(float*)(c + CV_CLIPX), *(float*)(c + CV_CLIPY));
    if (g_diagLeft > 0) {
        --g_diagLeft;
        Log("CP canvas=%p org=%.0f,%.0f cur=%.0f,%.0f clip=%.0f,%.0f zoom=%.3f px=%d text=\"%s\"",
            canvas, orgX, orgY, curX, curY, *(float*)(c + CV_CLIPX), *(float*)(c + CV_CLIPY),
            *(float*)(c + 0xB0), px, WideToUtf8(text).c_str());
    }
    // 引擎这里只画一行且不做中文折行（GUI 的换行由 UCanvas::WrapStringToArray 用 UFont 度量做，
    // 中文在那边全被当成空格宽 → 行会拉得很长）。所以在绘制端自己按 ClipX 再折一次，
    // 并按 ClipY 截断——否则长句会画出 PDA/OPSAT 的文本框。
    float clipX = *(float*)(c + CV_CLIPX), clipY = *(float*)(c + CV_CLIPY);
    float spaceX = *(float*)(c + CV_SPACEX), spaceY = *(float*)(c + CV_SPACEY);
    std::vector<std::wstring> lines;
    SplitLines(text, clipX - spaceX, px, spaceX, lines);
    float lh = LineHeight(px) + spaceY;
    size_t total = lines.size();

    // 引擎的长文本滑窗依赖 WrapStringToArray 的正确切行；中文那边切不出来，所以窗口一直是第一页。
    // 这里在绘制端补一个「每 0.8 s 滚一行」的窗口（GUILabel 的 fScrollingInterval 就是 0.8），
    // 纯绘制、不碰引擎内存。
    size_t first = 0;
    if (total > 1 && (float)total * lh > clipY + 1.0f) {
        int visible = (int)(clipY / lh);
        if (visible < 1) visible = 1;
        if ((int)total > visible) {
            std::wstring key(text);
            long long now = (long long)GetTickCount64();
            auto it = g_scrollStart.find(key);
            if (it == g_scrollStart.end()) {
                if (g_scrollStart.size() > 64) g_scrollStart.clear();
                g_scrollStart[key] = now;
                it = g_scrollStart.find(key);
            }
            long long el = now - it->second;
            size_t maxFirst = total - (size_t)visible;
            size_t f = (size_t)(el / 800);
            if (f > maxFirst) f = maxFirst;
            first = f;
        }
    }

    for (size_t i = first; i < total; ++i) {
        float y = curY + (float)(i - first) * lh;
        if (y >= clipY) break;
        if (!lines[i].empty()) QueueText(px, lines[i], orgX + curX, orgY + y, color);
    }
}

static void __attribute__((thiscall)) HookTextSize
    (void* canvas, const wchar_t* text, float* xl, float* yl)
{
    if (g_engineDraw) {
        if (canvas) PatchFont(*(void**)((unsigned char*)canvas + CV_FONT));
        if (g_origTextSize) g_origTextSize(canvas, text, xl, yl);
        return;
    }
    if (!g_render || !g_fontReady || !text || !canvas || !HasCJK(text)) {
        if (g_origTextSize) g_origTextSize(canvas, text, xl, yl);
        return;
    }
    void* font = *(void**)((unsigned char*)canvas + CV_FONT);
    int px = PickPx(font);
    unsigned char* c = (unsigned char*)canvas;
    float spaceX = *(float*)(c + CV_SPACEX), spaceY = *(float*)(c + CV_SPACEY);
    float clipX = *(float*)(c + CV_CLIPX);
    NoteCanvas(clipX, *(float*)(c + CV_CLIPY));
    std::vector<std::wstring> lines;
    SplitLines(text, clipX - spaceX, px, spaceX, lines);
    float maxW = 0.0f;
    for (size_t i = 0; i < lines.size(); ++i) {
        float w = (float)MeasureWidth(lines[i].c_str(), lines[i].size(), px);
        if (w > maxW) maxW = w;
    }
    if (xl) *xl = maxW;
    if (yl) *yl = (float)lines.size() * (LineHeight(px) + spaceY);
}

static void __attribute__((thiscall)) HookClippedStrLen
    (void* canvas, void* font, float sx, float sy, int* xl, int* yl, const wchar_t* text)
{
    if (g_engineDraw) {
        PatchFont(font);
        if (g_origClippedStrLen) g_origClippedStrLen(canvas, font, sx, sy, xl, yl, text);
        return;
    }
    if (!g_render || !g_fontReady || !text || !canvas || !HasCJK(text)) {
        if (g_origClippedStrLen) g_origClippedStrLen(canvas, font, sx, sy, xl, yl, text);
        return;
    }
    int px = PickPx(font);
    NoteCanvas(*(float*)((unsigned char*)canvas + CV_CLIPX),
               *(float*)((unsigned char*)canvas + CV_CLIPY));
    std::wstring s(text);
    bool multiline = false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n') { multiline = true; s[i] = L' '; }
    }
    if (xl) *xl = MeasureWidth(s.c_str(), s.size(), px);
    if (yl) {
        // 单行返回“墨迹高”：引擎用 YL 做垂直居中（CurY = H/2 - YL/2），
        // 而我们是按墨迹对齐画的，只有返回墨迹高才能让文字真正居中（§11.21）。
        AtlasPage* a = GetAtlasForPx(px);
        float iw = 0.0f, ih = 0.0f;
        float sc = a ? (float)px / (float)a->px : 1.0f;
        if (!multiline && a && AtlasInkBox(a, s, nullptr, nullptr, &iw, &ih) && ih > 0.0f)
            *yl = (int)(ih * sc + 0.5f);
        else
            *yl = (int)LineHeight(px);
    }
}

// GUI 的多行文本切行走 UCanvas::WrapStringToArray，它用 UFont::RemapChar 取字宽——
// 中文在引擎字体里全被映射成空格，切出来的“行”长得离谱，导致 GUILabel 的滑动窗口失效、
// 长句溢出文本框。这里用图集度量自己切，并按引擎的 TArray<FString> 布局填回去。
static void __attribute__((thiscall)) HookWrapStringToArray
    (void* canvas, const wchar_t* text, void* outArray, float maxW, void* font, wchar_t brk)
{
    // 这个函数本身会用 UFont::RemapChar 量宽（中文=空格宽），还会在“分隔字符”处断行；
    // GUILabel 传进来的分隔符是 L'|'。
    // 我们**不去写引擎的 TArray**（上一版那样会破坏堆、导致闪退），
    // 而是先用自己的图集度量切好行，再用该分隔符拼回去交给原函数——
    // 数组、字符串全部由引擎自己分配和释放。
    static int diag = 0;
    if (!g_origWrap) return;

    UeTArray* arr = (UeTArray*)outArray;
    bool can = g_render && g_fontReady && text && canvas && outArray && HasCJK(text) &&
               Readable(arr, sizeof(UeTArray)) && arr->Num == 0 && brk != 0;
    if (can) {
        std::wstring s(text);
        can = (s.find(brk) == std::wstring::npos);      // 文本自带分隔符就不插手
    }
    if (can) {
        void* fnt = font ? font : *(void**)((char*)canvas + CV_FONT);
        int px = PickPx(fnt);
        float spaceX = *(float*)((char*)canvas + CV_SPACEX);
        std::vector<std::wstring> lines;
        SplitLines(text, maxW > 1.0f ? maxW : 0.0f, px, spaceX, lines);
        if (lines.size() > 1) {
            std::wstring joined;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (i) joined += brk;
                joined += lines[i];
            }
            g_origWrap(canvas, joined.c_str(), outArray, maxW, font, brk);
            if (diag < 8) {
                ++diag;
                Log("WRAP brk=%04X lines=%d -> elements=%d text=\"%s\"",
                    (unsigned)brk, (int)lines.size(), arr->Num, WideToUtf8(text).c_str());
            }
            return;
        }
    }
    g_origWrap(canvas, text, outArray, maxW, font, brk);
}

// 图块探针：GUI 的按钮/背景是用 DrawTileStretched 在 CurX/CurY 处画的。
// 记下前 16 个矩形，用来判断“文字坐标”与“按钮实际位置”是否同一套坐标系（只读、不改行为）。
