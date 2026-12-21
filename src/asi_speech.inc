// ---- speech/talk 字幕：关卡文本目录 + 官方繁中 Talk/Speech 闸门 ----
//
// 官方 CHT Echelon.dll：
//   AEPattern::Talk / Speech 把 EPlayerController.iShowSubTitle(+0x580) 置 1；
//   SND 的 tracking 样本（本构建 SND+0x15DD0，event type==1）到来时，
//   AEPlayerController::SubTitleBegin 消费闸门：用十进制事件 id 查 HUD.int [SubTitle]。
//   CHT 脚本还把大量英文版 Talk(Sound) 改写为
//   Speech(Localize("Section","Key","Localization\\Pkg"), Sound)，文本来自关卡 .int。
//
// 本模块（v1.2.1）：
//   * 闸门区分 kind = SPEECH / TALK：
//       SPEECH —— AEPattern::Speech（原生文本）或 AEPattern::Talk 在
//                 Subtitle_speech.txt 命中关卡文本键（官方 CHT 特意补的字幕，
//                 如 Play_43_011_03 -> P431_Civil3 / Speech_0003L）；
//       TALK   —— AEPattern::Talk 未命中目录，或 EPawn::_Talk（bark，talk 包含 bark）。
//   * 文本不再来自 Subtitles.txt：
//       SPEECH 由 Core.dll Localize() 直接取样当前语言关卡文本（修复文本变体）；
//       TALK   按事件 id 查 Subtitle_talk.txt [SubTitle]（呼喝/无线电等）。
//   * SCSC 式双框：主框 g_chMain = SPEECH + 非 bark TALK（SPEECH 关卡文本 / TALK 查 [SubTitle]）；
//     bark 框 g_chBark = EPawn::_Talk 独立调用（bark，查 [SubTitle] + bark 装饰），两框互不打断。

#define SPEECH_GATE_TTL_MS 3000

// ---- 闸门锁 ----
static CRITICAL_SECTION g_gateLock;
static INIT_ONCE g_gateOnce = INIT_ONCE_STATIC_INIT;
static LONG g_gateLockReady = 0;

static BOOL CALLBACK GateInitOnce(PINIT_ONCE, PVOID, PVOID*)
{
    InitializeCriticalSection(&g_gateLock);
    InterlockedExchange(&g_gateLockReady, 1);
    return TRUE;
}

static void GateEnsureLock()
{
    if (!g_gateLockReady) InitOnceExecuteOnce(&g_gateOnce, GateInitOnce, nullptr, nullptr);
}

struct GateSlot {
    int kind = GATE_NONE;
    DWORD tick = 0;
    std::wstring text;
    bool hasText = false;
    bool native = false;
    unsigned token = 0;
    std::string source;
};
static GateSlot g_gateMain;      // SPEECH / 非 bark TALK -> 主字幕框
static GateSlot g_gateBark;      // BARK -> bark 框
static unsigned g_gateSeq = 0;

static std::string LowerAscii(const std::string& s)
{
    std::string r = s;
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i] >= 'A' && r[i] <= 'Z') r[i] = (char)(r[i] - 'A' + 'a');
    return r;
}

static std::wstring TrimWide(const std::wstring& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

// ---- 关卡文本目录：Class <TAB> SoundShort <TAB> Section <TAB> Key <TAB> Package ----
static void SpeechCatalogLoad()
{
    g_speechCatalog.clear();
    char path[MAX_PATH];
    _snprintf(path, sizeof(path), "%s\\Subtitle_speech.txt", g_dataDirA);
    path[sizeof(path) - 1] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) {
        Log("speech: catalog not found (%s)", path);
        return;
    }
    std::string all;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
    fclose(f);

    int entries = 0;
    size_t pos = 0;
    while (pos < all.size()) {
        size_t e = all.find('\n', pos);
        if (e == std::string::npos) e = all.size();
        std::string line = all.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        // 5 列：Class / Sound / Section / Key / Package（Package 原文保留反斜杠）
        std::string cols[5];
        size_t start = 0;
        int nc = 0;
        for (int i = 0; i < 4; ++i) {
            size_t t = line.find('\t', start);
            if (t == std::string::npos) break;
            cols[nc++] = line.substr(start, t - start);
            start = t + 1;
        }
        if (nc < 4) continue;
        cols[4] = line.substr(start);
        if (Trim(cols[0]).empty() || Trim(cols[1]).empty()) continue;

        std::string mapKey = LowerAscii(Trim(cols[0])) + "\x1f" + LowerAscii(Trim(cols[1]));
        SpeechKey sk;
        sk.section = Utf8ToWide(Trim(cols[2]));
        sk.key = Utf8ToWide(Trim(cols[3]));
        sk.package = Utf8ToWide(Trim(cols[4]));
        if (sk.section.empty() || sk.key.empty() || sk.package.empty()) continue;
        g_speechCatalog[mapKey].push_back(sk);
        ++entries;
    }
    Log("speech: catalog loaded %d entries / %d keys from %s",
        entries, (int)g_speechCatalog.size(), path);
}

static void SpeechInit()
{
    GateEnsureLock();
    SpeechCatalogLoad();
}

static const wchar_t* PlatformClassName(void* obj)
{
    if (!obj) return nullptr;
    if (!g_getClass || !g_getName) return nullptr;
    if (!Readable(obj, 0x28)) return nullptr;
    void* cls = g_getClass(obj);
    if (!cls) return nullptr;
    return ObjName(cls);
}

// 解析 (Pattern 类名, 声音短名) -> 关卡文本键 -> Core.dll Localize() 当前语言文本
static bool SpeechResolve(void* self, void* sound, std::wstring& outText, std::string& outSource)
{
    outText.clear();
    outSource.clear();
    if (!g_subEnabled || !g_speechCatalogOn || g_speechCatalog.empty() || !sound) return false;
    const wchar_t* clsW = PlatformClassName(self);
    const wchar_t* sndW = ObjName(sound);
    if (!clsW || !sndW) {
        static int diag = 0;
        if ((g_debug & 1) && diag++ < 8)
            Log("[SPEECH] key unresolved (self=%p sound=%p class=%p soundName=%p GetClass=%p GetName=%p)",
                self, sound, (void*)clsW, (void*)sndW, (void*)g_getClass, (void*)g_getName);
        return false;
    }
    std::string clsA = LowerAscii(Trim(WideToUtf8(clsW)));
    std::string sndA = LowerAscii(Trim(WideToUtf8(sndW)));
    if (clsA.empty() || sndA.empty()) return false;
    outSource = clsA + "/" + sndA;
    std::string mapKey = clsA + "\x1f" + sndA;
    std::unordered_map<std::string, std::vector<SpeechKey> >::const_iterator it = g_speechCatalog.find(mapKey);
    if (it == g_speechCatalog.end() || it->second.empty()) return false;
    if (!g_coreLocalize) {
        static int once = 0;
        if (once++ < 4) Log("speech: Core Localize unresolved; catalog key %s skipped", outSource.c_str());
        return false;
    }
    // 同一 (类名, 声音名) 在脚本不同分支复用同一声音且文本不同（如 P431_Streetguard
    // Play_43_012_11 的 Speech_0003L/Speech_0005L）：按目录候选顺序循环选择。
    static std::unordered_map<std::string, unsigned> s_cursor;
    size_t nCand = it->second.size();
    unsigned start = (nCand > 1) ? (s_cursor[mapKey]++ % (unsigned)nCand) : 0;
    for (size_t j = 0; j < nCand; ++j) {
        const SpeechKey& k = it->second[(start + (unsigned)j) % (unsigned)nCand];
        const wchar_t* r = g_coreLocalize(k.section.c_str(), k.key.c_str(), k.package.c_str(), nullptr, 0);
        if (!r || !r[0] || !Readable(r, 2)) continue;
        std::wstring w(r);
        if (TrimWide(w).empty()) continue;
        outText = w;
        if (g_debug & 1)
            Log("[SPEECH] level_text %s -> %s.%s (pkg=%s) len=%u",
                outSource.c_str(), WideToUtf8(k.section.c_str()).c_str(),
                WideToUtf8(k.key.c_str()).c_str(), WideToUtf8(k.package.c_str()).c_str(),
                (unsigned)w.size());
        return true;
    }
    static int emptyLog = 0;
    if (emptyLog++ < 12)
        Log("[SPEECH] level_text empty %s (%d candidate keys)", outSource.c_str(), (int)it->second.size());
    return false;
}

// 用 USound 的字节长度估音频时长（与原有兜底一致），否则按字数估。
static int SpeechDurationMs(void* sound, const std::wstring& text)
{
    int ms = (int)text.size() * g_subMsPerChar;
    if (sound && g_subUseSoundLen && g_subSoundLenOff > 0 && g_subSoundLenOff < 0x100 &&
        Readable((char*)sound + g_subSoundLenOff, 4)) {
        unsigned bytes = *(unsigned*)((char*)sound + g_subSoundLenOff);
        if (bytes > 256u && bytes < (1u << 22)) {
            int m2 = (int)((unsigned long long)bytes * 1000ull / (unsigned)g_subBytesPerSec);
            if (m2 > ms) ms = m2;
        }
    }
    ms += g_subLinger;
    if (ms < g_subMin) ms = g_subMin;
    if (ms > g_subMax) ms = g_subMax;
    return ms;
}

static int SpeechDurationFromSample(unsigned samples, unsigned rate, const std::wstring& text, int linger)
{
    int ms;
    bool exact = (rate > 4000 && rate < 192000 && samples > 0 && samples < (1u << 24));
    if (exact)
        ms = (int)((unsigned long long)samples * 1000ull / rate);
    else {
        ms = 500 + (int)text.size() * 200;
        if (ms < 800) ms = 800;
        if (ms > 10000) ms = 10000;
    }
    ms += linger;
    if (ms < g_subMin) ms = g_subMin;
    if (ms > g_subMax) ms = g_subMax;
    return ms;
}

static std::wstring BarkDecor(const std::wstring& t)
{
    if (g_barkWrap.empty()) return t;
    return g_barkWrap + t + g_barkWrap;
}

// 兜底：SND 样本没有同步消费闸门时，直接把 speech 文本上屏到主框
static void SpeechPushDirect(const std::wstring& text, void* sound, const char* source, const char* how)
{
    if (!g_subEnabled || !g_subSpeech || text.empty()) return;
    int ms = SpeechDurationMs(sound, text);
    ChPush(g_chMain, text, ms, true);
    Log("[GATE] main speech %s dur=%d src=%s text=\"%s\"", how, ms,
        source ? source : "?", WideToUtf8(text.c_str()).c_str());
}

// ---- 闸门实现（SCSC 式：主闸门 SPEECH/TALK -> g_chMain；BARK -> g_chBark） ----
static void GateSetMainLocked(int kind, const std::wstring& text, bool hasText, bool native, const char* source)
{
    g_gateMain.kind = kind;
    g_gateMain.tick = GetTickCount();
    g_gateMain.text = text;
    g_gateMain.hasText = hasText;
    g_gateMain.native = native;
    g_gateMain.source = source ? source : "";
    ++g_gateSeq;
    if (g_gateSeq == 0) g_gateSeq = 1;
    g_gateMain.token = g_gateSeq;
}

static void GateSetSpeech(const std::wstring& text, bool native, bool hasText, const char* source)
{
    GateEnsureLock();
    EnterCriticalSection(&g_gateLock);
    GateSetMainLocked(GATE_SPEECH, text, hasText, native, source);
    unsigned tok = g_gateMain.token;
    LeaveCriticalSection(&g_gateLock);
    if (g_debug & 1)
        Log("[GATE] set speech(main) token=%u src=%s has_text=%d native=%d len=%u",
            tok, source ? source : "?", hasText ? 1 : 0, native ? 1 : 0, (unsigned)text.size());
}

static void GateSetTalk(const char* source)
{
    GateEnsureLock();
    EnterCriticalSection(&g_gateLock);
    GateSetMainLocked(GATE_TALK, std::wstring(), false, false, source);
    unsigned tok = g_gateMain.token;
    LeaveCriticalSection(&g_gateLock);
    if (g_debug & 1)
        Log("[GATE] set talk(main) token=%u src=%s", tok, source ? source : "?");
}

static void GateSetBark(const char* source)
{
    GateEnsureLock();
    EnterCriticalSection(&g_gateLock);
    g_gateBark.kind = GATE_BARK;
    g_gateBark.tick = GetTickCount();
    g_gateBark.text.clear();
    g_gateBark.hasText = false;
    g_gateBark.native = false;
    g_gateBark.source = source ? source : "";
    ++g_gateSeq;
    if (g_gateSeq == 0) g_gateSeq = 1;
    g_gateBark.token = g_gateSeq;
    unsigned tok = g_gateBark.token;
    LeaveCriticalSection(&g_gateLock);
    if (g_debug & 1)
        Log("[GATE] set bark token=%u src=%s", tok, source ? source : "?");
}

static void GateExpireLocked(DWORD now)
{
    if (g_gateMain.kind != GATE_NONE && (DWORD)(now - g_gateMain.tick) > SPEECH_GATE_TTL_MS) {
        g_gateMain.kind = GATE_NONE;
        g_gateMain.text.clear();
        g_gateMain.source.clear();
        g_gateMain.token = 0;
    }
    if (g_gateBark.kind != GATE_NONE && (DWORD)(now - g_gateBark.tick) > SPEECH_GATE_TTL_MS) {
        g_gateBark.kind = GATE_NONE;
        g_gateBark.source.clear();
        g_gateBark.token = 0;
    }
}

// 返回最近一次置位且仍有效的闸门 token（用于 HookTalk/HookSpeech 兜底判断）
static unsigned GateToken()
{
    GateEnsureLock();
    EnterCriticalSection(&g_gateLock);
    DWORD now = GetTickCount();
    GateExpireLocked(now);
    unsigned tok = 0;
    if (g_gateMain.kind != GATE_NONE && g_gateBark.kind != GATE_NONE)
        tok = (g_gateBark.tick > g_gateMain.tick) ? g_gateBark.token : g_gateMain.token;
    else if (g_gateMain.kind != GATE_NONE) tok = g_gateMain.token;
    else if (g_gateBark.kind != GATE_NONE) tok = g_gateBark.token;
    LeaveCriticalSection(&g_gateLock);
    return tok;
}

static bool GatePendingSpeech(unsigned token)
{
    if (!token) return false;
    GateEnsureLock();
    EnterCriticalSection(&g_gateLock);
    DWORD now = GetTickCount();
    GateExpireLocked(now);
    bool ok = g_gateMain.kind == GATE_SPEECH && g_gateMain.token == token;
    LeaveCriticalSection(&g_gateLock);
    return ok;
}

static void GateClearToken(unsigned token)
{
    if (!token) return;
    GateEnsureLock();
    EnterCriticalSection(&g_gateLock);
    if (g_gateMain.token == token) {
        g_gateMain.kind = GATE_NONE;
        g_gateMain.text.clear();
        g_gateMain.hasText = false;
        g_gateMain.source.clear();
        g_gateMain.token = 0;
    }
    if (g_gateBark.token == token) {
        g_gateBark.kind = GATE_NONE;
        g_gateBark.source.clear();
        g_gateBark.token = 0;
    }
    LeaveCriticalSection(&g_gateLock);
}

static void GateOnSample(unsigned id, unsigned samples, unsigned rate)
{
    if (!g_subEnabled) return;
    GateEnsureLock();
    GateSlot g;
    DWORD now = GetTickCount();
    EnterCriticalSection(&g_gateLock);
    GateExpireLocked(now);
    bool mainOn = g_gateMain.kind != GATE_NONE;
    bool barkOn = g_gateBark.kind != GATE_NONE;
    if (!mainOn && !barkOn) {
        LeaveCriticalSection(&g_gateLock);
        return;
    }
    // 同一个 SND 样本对应最近一次语音调用；两槽同时有效时取 tick 更新的那个
    if (mainOn && (!barkOn || g_gateMain.tick >= g_gateBark.tick)) {
        g = g_gateMain;
        g_gateMain.kind = GATE_NONE;
        g_gateMain.text.clear();
        g_gateMain.hasText = false;
        g_gateMain.source.clear();
        g_gateMain.token = 0;
    } else {
        g = g_gateBark;
        g_gateBark.kind = GATE_NONE;
        g_gateBark.source.clear();
        g_gateBark.token = 0;
    }
    LeaveCriticalSection(&g_gateLock);

    if (g.kind == GATE_SPEECH) {
        bool show = g.hasText && (g.native ? g_subSpeechNative : g_subSpeech);
        if (show) {
            int ms = SpeechDurationFromSample(samples, rate, g.text, g_subLinger);
            ChPush(g_chMain, g.text, ms, true);
            Log("[GATE] main speech hit id=%08X dur=%d src=%s text=\"%s\"", id, ms,
                g.source.c_str(), WideToUtf8(g.text.c_str()).c_str());
        } else if (g_debug & 1) {
            Log("[GATE] main speech consumed id=%08X src=%s (no text / mirror off)",
                id, g.source.c_str());
        }
        return;
    }

    // GATE_TALK（非 bark）/ GATE_BARK：都按事件 id 查 [SubTitle] 表
    if (!g_subTalk) return;
    std::unordered_map<unsigned, std::wstring>::const_iterator t = g_subTable.find(id);
    if (g.kind == GATE_TALK) {
        if (t != g_subTable.end() && !t->second.empty()) {
            int ms = SpeechDurationFromSample(samples, rate, t->second, g_subLinger);
            ChPush(g_chMain, t->second, ms, true);
            Log("[GATE] main talk hit id=%08X dur=%d src=%s text=\"%s\"", id, ms,
                g.source.c_str(), WideToUtf8(t->second.c_str()).c_str());
        } else {
            static int missLog = 0;
            if ((g_debug & 1) && missLog++ < 32)
                Log("[GATE] main talk miss id=%08X scene=%02X src=%s", id, id >> 16, g.source.c_str());
        }
        return;
    }

    // GATE_BARK
    if (t != g_subTable.end() && !t->second.empty()) {
        int ms = SpeechDurationFromSample(samples, rate, t->second, g_barkLinger);
        ChPush(g_chBark, BarkDecor(t->second), ms, true);
        Log("[GATE] bark hit id=%08X dur=%d src=%s text=\"%s\"", id, ms,
            g.source.c_str(), WideToUtf8(t->second.c_str()).c_str());
    } else {
        static int barkMissLog = 0;
        if ((g_debug & 1) && barkMissLog++ < 32)
            Log("[GATE] bark miss id=%08X scene=%02X src=%s", id, id >> 16, g.source.c_str());
    }
}
