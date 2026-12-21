// ---- 过场视频字幕（binkw32 + SRT） ----

// =====================================================================
// 过场视频字幕：binkw32 + SRT（参考 SCSC 的 SC1Subtitle，2026-12-17）
// 不重编码视频；钩 BinkOpen / BinkCopyToBuffer / BinkCopyToBufferRect / BinkClose，
// 按 BINK+0x0C 的帧号取 SRT 当前句，复用 DrawQueue 在 Unlock 里叠字。
// SRT：SC2Subtitle\VideoSubs\<视频名>.srt（UTF-8 / UTF-16 均可）
// =====================================================================
struct VidCue { double a, b; std::wstring text; };
static SRWLOCK  g_vidLock = SRWLOCK_INIT;
static std::vector<VidCue> g_vidCues;
static double   g_vidFps = 0.0;
static std::wstring g_vidBase;
static std::atomic<void*>    g_vidHandle{nullptr};
static std::atomic<bool>     g_vidActive{false};
static std::atomic<unsigned> g_vidFrame{0};
static std::atomic<DWORD>    g_vidLastTick{0};
static std::atomic<DWORD>    g_vidFirstTick{0};
static std::atomic<DWORD>    g_vidOpenTick{0};

static std::wstring TrimW2(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

static std::wstring SrtBytesToWide(const std::vector<unsigned char>& b)
{
    const unsigned char* p = b.data();
    size_t n = b.size();
    if (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) {
        std::wstring w; w.assign((const wchar_t*)(p + 2), (n - 2) / 2); return w;
    }
    if (n >= 2 && p[0] == 0xFE && p[1] == 0xFF) {
        size_t cnt = (n - 2) / 2; std::wstring w; w.resize(cnt);
        for (size_t i = 0; i < cnt; ++i) w[i] = (wchar_t)((p[2 + i * 2] << 8) | p[3 + i * 2]);
        return w;
    }
    if (n >= 3 && p[0] == 0xEF && p[1] == 0xBB && p[2] == 0xBF) { p += 3; n -= 3; }
    if (!n) return std::wstring();
    UINT cp = CP_UTF8;
    int wn = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, (const char*)p, (int)n, nullptr, 0);
    if (wn <= 0) { cp = CP_ACP; wn = MultiByteToWideChar(cp, 0, (const char*)p, (int)n, nullptr, 0); }
    if (wn <= 0) return std::wstring();
    std::wstring w; w.resize(wn);
    MultiByteToWideChar(cp, 0, (const char*)p, (int)n, &w[0], wn);
    return w;
}

// "00:01:02,500" -> 62.5 秒；失败返回 -1
static double SrtTime(const std::wstring& s, size_t& pos)
{
    while (pos < s.size() && (s[pos] == L' ' || s[pos] == L'\t')) ++pos;
    int hh = 0, mm = 0, ss = 0, ms = 0;
    if (swscanf(s.c_str() + pos, L"%d:%d:%d,%d", &hh, &mm, &ss, &ms) != 4 &&
        swscanf(s.c_str() + pos, L"%d:%d:%d.%d", &hh, &mm, &ss, &ms) != 4)
        return -1.0;
    while (pos < s.size()) {
        wchar_t c = s[pos];
        if ((c >= L'0' && c <= L'9') || c == L':' || c == L',' || c == L'.') ++pos;
        else break;
    }
    return hh * 3600.0 + mm * 60.0 + ss + ms / 1000.0;
}

static bool ParseSrt(const std::wstring& text, std::vector<VidCue>& cues)
{
    cues.clear();
    size_t pos = 0;
    std::vector<std::wstring> lines;
    while (pos <= text.size()) {
        size_t e = text.find(L'\n', pos);
        std::wstring ln = text.substr(pos, e == std::wstring::npos ? std::wstring::npos : e - pos);
        if (!ln.empty() && ln.back() == L'\r') ln.pop_back();
        lines.push_back(ln);
        if (e == std::wstring::npos) break;
        pos = e + 1;
    }
    for (size_t i = 0; i < lines.size();) {
        std::wstring t = TrimW2(lines[i]);
        size_t arrow = t.find(L"-->");
        if (arrow == std::wstring::npos) { ++i; continue; }
        size_t p = 0;
        double a = SrtTime(t, p);
        size_t p2 = arrow + 3;
        double b = SrtTime(t, p2);
        if (a < 0 || b < 0 || b < a) { ++i; continue; }
        ++i;
        std::wstring body;
        while (i < lines.size()) {
            std::wstring tr = TrimW2(lines[i]);
            if (tr.empty()) break;
            if (tr.find(L"-->") != std::wstring::npos) break;
            if (!body.empty()) body += L'\n';
            body += lines[i];
            ++i;
        }
        body = TrimW2(body);
        if (!body.empty()) cues.push_back({ a, b, body });
        while (i < lines.size() && TrimW2(lines[i]).empty()) ++i;
    }
    std::sort(cues.begin(), cues.end(),
              [](const VidCue& x, const VidCue& y) { return x.a < y.a; });
    return !cues.empty();
}

static std::wstring VideoBaseName2(const char* name)
{
    if (!name || !*name) return std::wstring();
    char a[MAX_PATH * 2]; lstrcpynA(a, name, sizeof(a));
    char* base = a;
    for (char* p = a; *p; ++p) if (*p == '\\' || *p == '/') base = p + 1;
    char* dot = strrchr(base, '.');
    if (dot && !_stricmp(dot, ".bik")) *dot = 0;
    wchar_t w[512] = {0};
    MultiByteToWideChar(CP_ACP, 0, base, -1, w, 512);
    return w;
}

// .bik 头：+0x1C 分子 / +0x20 分母
static double BikFps(const char* name)
{
    if (!name || !*name) return 0.0;
    wchar_t wname[MAX_PATH * 2] = {0};
    MultiByteToWideChar(CP_ACP, 0, name, -1, wname, MAX_PATH * 2);
    std::wstring base = VideoBaseName2(name);
    std::wstring self = g_dirW;
    std::wstring cand[4] = {
        wname,
        self + L"\\..\\Videos\\" + base + L".bik",
        self + L"\\..\\" + base + L".bik",
        self + L"\\" + base + L".bik",
    };
    for (int k = 0; k < 4; ++k) {
        HANDLE h = CreateFileW(cand[k].c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        unsigned char hdr[0x24] = {0};
        DWORD rd = 0;
        BOOL ok = ReadFile(h, hdr, sizeof(hdr), &rd, nullptr);
        CloseHandle(h);
        if (!ok || rd < 0x24) continue;
        if (!(hdr[0] == 'B' && hdr[1] == 'I' && hdr[2] == 'K')) continue;
        unsigned n = *(unsigned*)(hdr + 0x1C);
        unsigned d = *(unsigned*)(hdr + 0x20);
        if (!d) continue;
        double fps = (double)n / (double)d;
        if (fps >= 1.0 && fps <= 240.0) return fps;
    }
    return 0.0;
}

static bool LoadVideoSrt(const std::wstring& base, std::vector<VidCue>& cues)
{
    cues.clear();
    char nameA[512] = {0};
    WideCharToMultiByte(CP_ACP, 0, base.c_str(), -1, nameA, sizeof(nameA) - 1, nullptr, nullptr);
    char path[MAX_PATH];
    _snprintf(path, sizeof(path), "%s\\%s\\%s.srt", g_dataDirA, g_videoDir.c_str(), nameA);
    path[sizeof(path) - 1] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 8 * 1024 * 1024) { fclose(f); return false; }
    std::vector<unsigned char> raw((size_t)n);
    size_t got = fread(raw.data(), 1, raw.size(), f);
    fclose(f);
    if (got != raw.size()) return false;
    return ParseSrt(SrtBytesToWide(raw), cues);
}

static void OnVideoOpened(const char* name, void* bink, void* caller)
{
    if (!bink) return;
    std::wstring base = VideoBaseName2(name);
    double fps = BikFps(name);
    std::vector<VidCue> cues;
    bool ok = LoadVideoSrt(base, cues);

    AcquireSRWLockExclusive(&g_vidLock);
    g_vidCues.swap(cues);
    g_vidFps = fps;
    g_vidBase = base;
    size_t n = g_vidCues.size();
    ReleaseSRWLockExclusive(&g_vidLock);

    g_vidFrame.store(0);
    g_vidFirstTick.store(0);
    g_vidOpenTick.store(GetTickCount());
    g_vidLastTick.store(0);
    g_vidActive.store(true);
    g_vidHandle.store(bink);
    char cs[160];
    FormatCaller(caller, cs, sizeof(cs));
    Log("[VID] open name=%s base=%s fps=%.3f cues=%d caller=%s%s", name ? name : "",
        WideToUtf8(base.c_str()).c_str(), fps, (int)n, cs, ok ? "" : " (no srt)");
}

static void OnVideoFrame(void* bink)
{
    if (!bink || !Readable(bink, 0x10)) return;
    if (bink != g_vidHandle.load(std::memory_order_relaxed)) return;
    unsigned f = *(const unsigned*)((const char*)bink + 0x0C);
    if (f > 2000000u) return;
    DWORD now = GetTickCount();
    g_vidFrame.store(f, std::memory_order_relaxed);
    g_vidLastTick.store(now, std::memory_order_relaxed);
    if (g_vidFirstTick.load(std::memory_order_relaxed) == 0)
        g_vidFirstTick.store(now, std::memory_order_relaxed);
    g_vidActive.store(true, std::memory_order_relaxed);
}

static void OnVideoClosed(void* bink)
{
    if (!bink || bink != g_vidHandle.load()) return;
    g_vidActive.store(false);
    g_vidHandle.store(nullptr);
    std::wstring base;
    AcquireSRWLockExclusive(&g_vidLock);
    base.swap(g_vidBase);
    std::vector<VidCue>().swap(g_vidCues);
    g_vidFps = 0.0;
    ReleaseSRWLockExclusive(&g_vidLock);
    Log("[VID] close base=%s frame=%u", WideToUtf8(base.c_str()).c_str(), g_vidFrame.load());
}

// 本帧应显示的视频字幕（可能为空）；返回 false = 当前没有视频在放
static bool UpdateVideoSubtitle(DWORD now, std::wstring* out)
{
    out->clear();
    void* h = g_vidHandle.load(std::memory_order_relaxed);
    DWORD last = g_vidLastTick.load(std::memory_order_relaxed);
    bool active = g_vidActive.load(std::memory_order_relaxed) && h &&
                  (last == 0 || now - last <= 1500);
    if (!active) return false;
    unsigned frame = g_vidFrame.load(std::memory_order_relaxed);

    AcquireSRWLockShared(&g_vidLock);
    double fps = g_vidFps;
    double t;
    if (fps > 0.1) t = (frame > 0 ? (double)(frame - 1) : 0.0) / fps;
    else {
        DWORD t0 = g_vidFirstTick.load(std::memory_order_relaxed);
        if (!t0) t0 = g_vidOpenTick.load(std::memory_order_relaxed);
        t = (double)(now - t0) / 1000.0;
    }
    const VidCue* hit = nullptr;
    for (size_t i = 0; i < g_vidCues.size(); ++i) {
        const VidCue& c = g_vidCues[i];
        if (t >= c.a && t < c.b && (!hit || c.a >= hit->a)) hit = &c;
    }
    if (hit) *out = hit->text;
    ReleaseSRWLockShared(&g_vidLock);
    return true;
}

typedef void* (__stdcall *PFN_BinkOpen)(const char*, unsigned);
typedef int   (__stdcall *PFN_BinkCopy)(void*, void*, unsigned, unsigned, unsigned, unsigned, unsigned);
typedef int   (__stdcall *PFN_BinkCopyRect)(void*, void*, unsigned, unsigned, unsigned, unsigned,
                                            unsigned, unsigned, unsigned, unsigned, unsigned);
typedef void  (__stdcall *PFN_BinkClose)(void*);
static PFN_BinkOpen     g_origBinkOpen = nullptr;
static PFN_BinkCopy     g_origBinkCopy = nullptr;
static PFN_BinkCopyRect g_origBinkCopyRect = nullptr;
static PFN_BinkClose    g_origBinkClose = nullptr;

static void* __stdcall HookBinkOpen(const char* name, unsigned flags)
{
    void* caller = __builtin_return_address(0);
    void* b = g_origBinkOpen ? g_origBinkOpen(name, flags) : nullptr;
    if (b) OnVideoOpened(name, b, caller);
    return b;
}
static int __stdcall HookBinkCopy(void* bink, void* dst, unsigned pitch, unsigned height,
                                  unsigned x, unsigned y, unsigned flags)
{
    OnVideoFrame(bink);
    return g_origBinkCopy ? g_origBinkCopy(bink, dst, pitch, height, x, y, flags) : 0;
}
static int __stdcall HookBinkCopyRect(void* bink, void* dst, unsigned pitch, unsigned height,
                                      unsigned x, unsigned y, unsigned sx, unsigned sy,
                                      unsigned sw, unsigned sh, unsigned flags)
{
    OnVideoFrame(bink);
    return g_origBinkCopyRect ? g_origBinkCopyRect(bink, dst, pitch, height, x, y, sx, sy, sw, sh, flags) : 0;
}
static void __stdcall HookBinkClose(void* bink)
{
    OnVideoClosed(bink);
    if (g_origBinkClose) g_origBinkClose(bink);
}

static void EnsureVideoHooks()
{
    static bool tried = false;
    if (tried || !g_videoOn) return;
    HMODULE m = GetModuleHandleA("binkw32.dll");
    if (!m) m = LoadLibraryA("binkw32.dll");
    if (!m) { Log("video: binkw32 not loaded"); return; }
    tried = true;
    struct Item { const char* name; void* detour; void** orig; };
    Item items[] = {
        { "_BinkOpen@8", (void*)&HookBinkOpen, (void**)&g_origBinkOpen },
        { "_BinkCopyToBuffer@28", (void*)&HookBinkCopy, (void**)&g_origBinkCopy },
        { "_BinkCopyToBufferRect@44", (void*)&HookBinkCopyRect, (void**)&g_origBinkCopyRect },
        { "_BinkClose@4", (void*)&HookBinkClose, (void**)&g_origBinkClose },
    };
    for (int i = 0; i < 4; ++i) {
        void* fn = (void*)GetProcAddress(m, items[i].name);
        if (!fn) { Log("video: %s not found", items[i].name); continue; }
        MH_STATUS st = MH_CreateHook(fn, items[i].detour, items[i].orig);
        if (st == MH_OK) MH_EnableHook(fn);
        Log("video: hook %s -> %d (%p)", items[i].name, (int)st, fn);
    }
}
