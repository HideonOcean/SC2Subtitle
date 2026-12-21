// ---- 字幕：通道、SND/Talk/Speech、Subtitle_talk.txt ----

// =====================================================================
// 字幕：官方繁中的 DrawSubTitle 是「白字、SetOrigin(80,400)、SetClip(480,480)、
// SetPos(320,400)、TXT_CENTER、按总时长逐行推进」。Steam 版没有这套脚本，
// 我们在 ASI 里复刻：钩 AEPattern::Talk(Sound, Scene, ?, Row, ?)，用
// key = (Scene<<16)|Row 去查 HUD.int 的 [SubTitle] 表（与官中同键），
// 显示时长按字数估（ms/字，夹在 min..max）。
// =====================================================================
typedef void (__attribute__((thiscall)) *Talk_t)(void* self, void* sound, int scene,
                                                 float a, int row, float b);
static Talk_t g_origTalk = nullptr;

// 一条通道是否还在显示
static bool ChShowing(const SubChannel& c, DWORD now)
{
    return !c.text.empty() && c.start && (long)(now - c.start) < (long)c.dur;
}

// 真正切换显示内容
static void ChApply(SubChannel& c, const std::wstring& t, int ms)
{
    if (ms < g_subMin) ms = g_subMin;
    if (ms > g_subMax) ms = g_subMax;
    c.text = t;
    c.start = GetTickCount();
    c.dur = (DWORD)ms;
    c.pend = false;
    g_subSetTick = c.start;
    if (g_debug & 1) {
        Log("[SUB] %s len=%u dur=%d text=\"%s\"",
            (&c == &g_chBark) ? "bark" : "main", (unsigned)t.size(), ms,
            WideToUtf8(t.c_str()).c_str());
    }
}

// 照 SC1Subtitle 的 PushText：A 同文本忽略 / B 未满最短可见挂起 / C 直接替换。
// exact=true（采样节点给出的确定句）不受最短可见约束，直接替换并清挂起。
static void ChPush(SubChannel& c, const std::wstring& t, int ms, bool exact)
{
    if (t.empty()) return;
    DWORD now = GetTickCount();
    bool showing = ChShowing(c, now);
    if (showing && t == c.text) return;
    if (exact || !showing) { ChApply(c, t, ms); return; }
    DWORD minMs = (&c == &g_chBark) ? BARK_MIN_MS : SUB_MIN_MS;
    if ((now - c.start) < minMs) {
        c.pendText = t; c.pendAt = now; c.pendDur = ms; c.pend = true;
        return;
    }
    ChApply(c, t, ms);
}

// 每帧推进挂起项（SC1 的 PumpPending / PumpBark）
static void ChPump(SubChannel& c, DWORD now)
{
    if (!c.pend) return;
    DWORD ttl = (&c == &g_chBark) ? BARK_PEND_TTL_MS : SUB_PEND_TTL_MS;
    if (now - c.pendAt > ttl) { c.pend = false; return; }
    DWORD minMs = (&c == &g_chBark) ? BARK_MIN_MS : SUB_MIN_MS;
    if (ChShowing(c, now) && (now - c.start) < minMs) return;
    std::wstring t = c.pendText;
    int d = c.pendDur;
    c.pend = false;
    ChApply(c, t, d);
}

static void SubtitlePump()
{
    DWORD now = GetTickCount();
    ChPump(g_chMain, now);
    ChPump(g_chBark, now);
}

// 单文件字幕表：
//   [SubTitle]
//   <十进制 key>=<文本>          key = scene<<16 | SndResourceM mid
// 只承载 talk 通道（[SubTitle]）；speech 文本由 speech_catalog + 关卡 .int 提供。
static void SubtitleLoad()
{
    SpeechInit();                          // 闸门锁 + Subtitle_speech.txt（缺失不阻塞）
    char path[MAX_PATH];
    _snprintf(path, sizeof(path), "%s\\Subtitle_talk.txt", g_dataDirA);
    path[sizeof(path) - 1] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) { Log("subtitle: table not found (%s)", path); return; }
    std::string all; char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) all.append(buf, n);
    fclose(f);

    int section = 0;                       // 0 = [SubTitle]，-1 = 其它段（忽略）
    int nsub = 0;
    size_t pos = 0;
    while (pos < all.size()) {
        size_t e = all.find('\n', pos);
        if (e == std::string::npos) e = all.size();
        std::string line = all.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[' && line.size() > 1 && line[1] == '#') continue;   // [##] 注释行
        if (line[0] == '[') {
            section = (line.find("SubTitle") != std::string::npos) ? 0 : -1;
            continue;
        }
        if (section != 0) continue;
        size_t sep = line.find('=');
        if (sep == std::string::npos) continue;
        std::string k = line.substr(0, sep);
        std::string v = line.substr(sep + 1);
        unsigned key = (unsigned)strtoul(k.c_str(), nullptr, 10);
        std::wstring w = Utf8ToWide(v);
        if (!w.empty()) { g_subTable[key] = w; ++nsub; }
    }
    Log("subtitle: loaded %d [SubTitle] entries from %s", nsub, path);
}

// AEPattern::Speech 本构建入参：FString 16 字节 {wchar_t* Data; int Num; int Max; byte flags+pad}
// 注意：必须是 16 字节（原函数 thiscall ret 0x28）；之前漏了第 4 个 dword 写成 12 字节，
// 导致 Orig Speech 参数错位并让调用方栈少弹出 4 字节（2026-12-18 崩溃分析发现）。
struct FStringArg { const wchar_t* Data; int Num; int Max; int Extra; };
static_assert(sizeof(FStringArg) == 16, "FString arg must be 16 bytes");
typedef void (__attribute__((thiscall)) *Speech_t)(void* self, FStringArg text, void* sound,
                                                  int a, unsigned char b, unsigned char c,
                                                  float d, int e);
static Speech_t g_origSpeech = nullptr;

// >0 表示正在 AEPattern::Speech / AEPattern::Talk 内部（它们的 _Talk 属于 speech 调用链，
// HookPawnTalk 不应再误判为 bark/talk 闸门）
static int g_specialCallDepth = 0;

static const wchar_t* ObjName(void* obj)
{
    if (!obj || !g_getName || !Readable(obj, 0x40)) return nullptr;
    const wchar_t* n = g_getName(obj);
    return (n && Readable(n, 2)) ? n : nullptr;
}

static void __attribute__((thiscall)) HookSpeech(void* self, FStringArg text, void* sound,
                                                 int a, unsigned char b, unsigned char c,
                                                 float d, int e)
{
    std::wstring w;
    bool hasText = false;
    if (g_subEnabled && g_subSpeechNative) {
        const wchar_t* t = text.Data;
        if (t && text.Num > 0 && text.Num < 512) {
            w = std::wstring(t);
            hasText = !w.empty();
        }
    }
    unsigned tok = 0;
    if (g_subEnabled) {
        // 官方 CHT：Speech 置闸门（本设计类型 SPEECH）；原生文本仅在 speech_native 开启时镜像
        GateSetSpeech(w, true, hasText, "Speech");
        tok = GateToken();
        ++g_specialCallDepth;
    }
    if (g_origSpeech) g_origSpeech(self, text, sound, a, b, c, d, e);
    if (g_subEnabled) {
        --g_specialCallDepth;
        if (tok && GatePendingSpeech(tok)) {
            GateClearToken(tok);
            if (hasText) SpeechPushDirect(w, sound, "Speech/native", "fallback");
        }
    }
}

typedef int (__attribute__((thiscall)) *PawnTalk_t)(void* self, void* sound, int b);
static PawnTalk_t g_origPawnTalk = nullptr;

static int __attribute__((thiscall)) HookPawnTalk(void* self, void* sound, int b)
{
    const wchar_t* nm = ObjName(sound);
    bool bark = (g_specialCallDepth == 0);
    unsigned tok = 0;
    if (g_subEnabled && bark) {
        // EPawn::_Talk 直接调用 = bark/talk（talk 包含 bark）；事件 id 由 SND 样本消费
        GateSetBark("bark");
        tok = GateToken();
    }
    static int n = 0;
    if (n < 12) {
        ++n;
        Log("ptalk: self=%p sound=%p b=%d name=\"%s\" %s", self, sound, b,
            nm ? WideToUtf8(nm).c_str() : "(?)", bark ? "[talk]" : "[speech-chain]");
    }
    int ret = g_origPawnTalk ? g_origPawnTalk(self, sound, b) : 0;
    if (tok && ret == 0) GateClearToken(tok);   // 没播起来就不留待消费闸门
    return ret;
}

static void __attribute__((thiscall)) HookTalk(void* self, void* sound, int scene,
                                               float a, int row, float b)
{
    // SCPT AEPattern::Talk(Sound, CharacterIndex, Delay, blatent, progression)：
    // 英文版这里的对白大多对应官方繁中的 Speech(Localize(关卡文本), Sound)；
    // 命中 speech_catalog → SPEECH 闸门（文本取关卡 .int）；未命中 → TALK 闸门（照旧查 [SubTitle]）。
    std::wstring text;
    std::string src;
    bool isSpeech = false;
    unsigned tok = 0;
    if (g_subEnabled) {
        isSpeech = SpeechResolve(self, sound, text, src);
        if (isSpeech) {
            GateSetSpeech(text, false, true, src.c_str());
            tok = GateToken();
        } else {
            GateSetTalk(src.empty() ? "Talk" : src.c_str());
            static int missLog = 0;
            if ((g_debug & 1) && missLog++ < 16)
                Log("[SPEECH] catalog miss %s -> talk gate", src.empty() ? "(unknown)" : src.c_str());
        }
        ++g_specialCallDepth;
    }
    if (g_origTalk) g_origTalk(self, sound, scene, a, row, b);
    if (g_subEnabled) {
        --g_specialCallDepth;
        if (isSpeech && tok && GatePendingSpeech(tok)) {
            // SND 样本未同步消费闸门（如该语音不走 SND+0x15DD0）：直接上屏并清闸门
            GateClearToken(tok);
            SpeechPushDirect(text, sound, src.c_str(), "fallback");
        }
    }
}

// 把四边形裁到画布坐标下的 (L,T)-(R,B)，同时按比例收 UV。返回是否还剩可见部分。
// 与引擎 FUN_104458A0 的裁剪一致：字形只有一部分在框内时，引擎是“裁剪”而不是整字丢弃，
// 所以滚动到一半的那一行只会露出半截字（这正是 PixelScrollText 想要的观感）。
static bool CropQuad(float& x0, float& y0, float& x1, float& y1,
                     float& u0, float& v0, float& u1, float& v1,
                     float L, float T, float R, float B)
{
    if (x1 <= L || x0 >= R || y1 <= T || y0 >= B) return false;
    const float w = x1 - x0, h = y1 - y0;
    if (w <= 0.0f || h <= 0.0f) return false;
    const float du = u1 - u0, dv = v1 - v0;
    if (x0 < L) { u0 += du * (L - x0) / w; x0 = L; }
    if (x1 > R) { u1 -= du * (x1 - R) / w; x1 = R; }
    if (y0 < T) { v0 += dv * (T - y0) / h; y0 = T; }
    if (y1 > B) { v1 -= dv * (y1 - B) / h; y1 = B; }
    return (x1 > x0) && (y1 > y0);
}

static void SplitLines(const wchar_t* text, float maxW, int px, float spaceX,
                       std::vector<std::wstring>& out)
{
    if (!text) return;
    const wchar_t* p = text;
    while (*p) {
        const wchar_t* seg = p;
        while (*p && *p != L'\n') ++p;
        size_t n = (size_t)(p - seg);
        if (n == 0) {
            out.push_back(std::wstring());
        } else {
            size_t i = 0;
            while (i < n) {
                size_t take = 0, lastSpace = (size_t)-1;
                float w = 0.0f;
                while (i + take < n) {
                    wchar_t ch = seg[i + take];
                    float adv = (float)CharAdv(px, ch) + spaceX;
                    if (maxW > 0 && w + adv > maxW && take > 0) break;
                    w += adv;
                    if (ch == L' ') lastSpace = take;
                    ++take;
                }
                if (i + take < n && lastSpace != (size_t)-1 && lastSpace + 1 < take)
                    take = lastSpace + 1;
                out.push_back(std::wstring(seg + i, take));
                i += take;
                while (i < n && seg[i] == L' ') ++i;
            }
        }
        if (*p == L'\n') ++p;
    }
}

typedef int (__cdecl *PlayInit_t)(void* a, int id, void* b, int c);
static PlayInit_t g_origPlayInit = nullptr;

static int __cdecl HookPlayInit(void* a, int id, void* b, int c)
{
    int ret = g_origPlayInit ? g_origPlayInit(a, id, b, c) : -1;
    // 官方 CHT 的 tracking 入口：SND+0x15DD0 在 [node+4]==1（event type 1）时
    // 用事件 id（scene<<16 | SndResourceM mid）进入 tracking；这里交给闸门按
    // SPEECH/TALK 类型消费：SPEECH -> speech 框，TALK -> [SubTitle] -> talk 框。
    if (g_subEnabled && b && Readable(b, 64)) {
        const volatile unsigned* q = (const volatile unsigned*)b;
        int type2 = (int)q[1];
        if (type2 == 1) GateOnSample(q[0], q[10], q[11]);
    }
    return ret;
}

