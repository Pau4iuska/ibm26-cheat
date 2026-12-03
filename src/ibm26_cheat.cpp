// ibm26_cheat.cpp - IBM 26 match result cheat (score + player points)
// Loaded into the game process. The real result comes from the simulator model
// (clsPartido -> clsEquipo -> clsJugador.nEstadistica), which is what SaveMatch
// persists and what the live scoreboard renders. The old SetMatchResult args
// only feed the phase-team tables, so we now rewrite the model itself:
//   - SIMULATOR_LINKER.SaveMatch(bool)          - before the DB rows are written
//   - UIPart_Simulator_Partido_Info.OnMatchQuarterEnd - before the scoreboard refresh
// SetMatchResult stays as a last-resort fallback.
// Config: %USERPROFILE%\Documents\IBM2026-tools\match_cheat.txt

#include <windows.h>
#include <shlobj.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <time.h>
#include <stdint.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------- il2cpp api
typedef void* (*fn_domain_get)();
typedef void** (*fn_domain_get_assemblies)(void*, size_t*);
typedef void* (*fn_assembly_get_image)(void*);
typedef void* (*fn_class_from_name)(void*, const char*, const char*);
typedef void* (*fn_class_get_method_from_name)(void*, const char*, int);
typedef void* (*fn_method_get_param)(void*, uint32_t);
typedef void* (*fn_class_from_type)(void*);
typedef void* (*fn_runtime_invoke)(void*, void*, void**, void**);
typedef void* (*fn_thread_attach)(void*);
typedef void* (*fn_object_new)(void*);

static fn_domain_get                 p_domain_get = nullptr;
static fn_domain_get_assemblies      p_domain_get_assemblies = nullptr;
static fn_assembly_get_image         p_assembly_get_image = nullptr;
static fn_class_from_name            p_class_from_name = nullptr;
static fn_class_get_method_from_name p_class_get_method_from_name = nullptr;
static fn_method_get_param           p_method_get_param = nullptr;
static fn_class_from_type            p_class_from_type = nullptr;
static fn_runtime_invoke             p_runtime_invoke = nullptr;
static fn_thread_attach              p_thread_attach = nullptr;
static fn_object_new                 p_object_new = nullptr;

static void* g_try_get_value = nullptr;   // MethodInfo* Dictionary<long,CStats_match_bplayer>.TryGetValue
static void* g_dict_class    = nullptr;   // Il2CppClass* Dictionary<long,CStats_match_bplayer>
static bool  g_dict_disabled = false;     // set when the warmup invoke self-test fails

// ---------------------------------------------------------------- hook types
typedef void (*SetMatchResult_t)(void* self, void* match, bool junior,
                                 short resultA, short resultB,
                                 void* statsMatch, void* statsPlayers);
static SetMatchResult_t g_orig = nullptr;

// ---------------------------------------------------------------- offsets
#include "offsets.h"

// ---- simulator model (the thing the game actually saves and renders)
typedef void (*SaveMatch_t)(bool junior);
typedef int  (*GetPuntosLocal_t)(void* self);
typedef void* (*GetMatch_t)();
typedef void* (*GetJugadores_t)(void* equipo, bool includeAll);
typedef bool  (*HasMatchEnded_t)();

static SaveMatch_t      g_saveMatch = nullptr;
static GetPuntosLocal_t g_getPuntosLocal = nullptr;
static GetMatch_t       g_getMatch = nullptr;
static GetJugadores_t   g_getJugadores = nullptr;
static HasMatchEnded_t  g_hasMatchEnded = nullptr;
static HMODULE          g_ga = nullptr;


// ---------------------------------------------------------------- paths / log
static wchar_t g_cfg_path[MAX_PATH] = {0};
static wchar_t g_log_path[MAX_PATH] = {0};
static CRITICAL_SECTION g_log_cs;
static bool g_log_cs_ready = false;

static void Log(const char* fmt, ...) {
    if (!g_log_cs_ready) return;
    EnterCriticalSection(&g_log_cs);
    HANDLE h = CreateFileW(g_log_path, FILE_APPEND_DATA,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        char buf[2048];
        SYSTEMTIME st; GetLocalTime(&st);
        int n = snprintf(buf, sizeof(buf), "[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
        va_list ap; va_start(ap, fmt);
        n += vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
        va_end(ap);
        if (n < 0) n = 0;
        if (n > (int)sizeof(buf) - 3) n = (int)sizeof(buf) - 3;
        buf[n++] = '\r'; buf[n++] = '\n'; buf[n] = 0;
        DWORD w = 0;
        WriteFile(h, buf, (DWORD)n, &w, nullptr);
        CloseHandle(h);
    }
    LeaveCriticalSection(&g_log_cs);
}

static void InitPaths() {
    wchar_t docs[MAX_PATH] = {0};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, SHGFP_TYPE_CURRENT, docs))) {
        DWORD n = GetEnvironmentVariableW(L"USERPROFILE", docs, MAX_PATH);
        if (n == 0) wcscpy_s(docs, L"C:\\Users\\Public");
        wcscat_s(docs, L"\\Documents");
    }
    wchar_t dir[MAX_PATH];
    _snwprintf_s(dir, MAX_PATH, _TRUNCATE, L"%s\\IBM2026-tools", docs);
    CreateDirectoryW(dir, nullptr);
    _snwprintf_s(g_cfg_path, MAX_PATH, _TRUNCATE, L"%s\\match_cheat.txt", dir);
    _snwprintf_s(g_log_path, MAX_PATH, _TRUNCATE, L"%s\\cheat_log.txt", dir);
}

// ---------------------------------------------------------------- config
// One player line carries the whole box score line:
//   p=<id>:<pts>:<reb>:<ast>:<stl>:<blk>:<to>:<pf>:<min>
// Anything left empty (or a line with only id:pts) keeps the simulated value.
struct PStat {
    int pts = -1;
    int reb = -1;
    int ast = -1;
    int stl = -1;
    int blk = -1;
    int to  = -1;
    int pf  = -1;
    float min = -1.0f;
    bool anyStat() const {
        return reb >= 0 || ast >= 0 || stl >= 0 || blk >= 0 || to >= 0 || pf >= 0 || min >= 0.0f;
    }
};

struct Cfg {
    bool armed = false;
    long long ts = 0;
    long long team = 3209;
    int mine = -1;
    int opp = -1;
    std::vector<long long> roster;
    std::map<long long, PStat> players;
};

static std::string ReadFileText(const wchar_t* path) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    DWORD sz = GetFileSize(h, nullptr);
    if (sz == INVALID_FILE_SIZE || sz > 1024 * 1024) { CloseHandle(h); return std::string(); }
    std::string out; out.resize(sz);
    DWORD rd = 0;
    if (sz) ReadFile(h, &out[0], sz, &rd, nullptr);
    out.resize(rd);
    CloseHandle(h);
    return out;
}

static std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b-1] == ' ' || s[b-1] == '\t' || s[b-1] == '\r' || s[b-1] == '\n')) b--;
    return s.substr(a, b - a);
}

static int ParseIntOr(const std::string& s, int def) {
    std::string t = Trim(s);
    if (t.empty()) return def;
    int v = atoi(t.c_str());
    return v < 0 ? def : v;
}

static float ParseFloatOr(const std::string& s, float def) {
    std::string t = Trim(s);
    if (t.empty()) return def;
    float v = (float)atof(t.c_str());
    return v < 0.0f ? def : v;
}

static bool ParseConfig(Cfg& c) {
    std::string txt = ReadFileText(g_cfg_path);
    if (txt.empty()) return false;

    size_t pos = 0;
    while (pos < txt.size()) {
        size_t nl = txt.find('\n', pos);
        if (nl == std::string::npos) nl = txt.size();
        std::string line = Trim(txt.substr(pos, nl - pos));
        pos = nl + 1;
        if (line.empty() || line[0] == '#') continue;

        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = Trim(line.substr(0, eq));
        std::string val = Trim(line.substr(eq + 1));

        if (key == "armed") {
            c.armed = (val == "1");
        } else if (key == "ts") {
            c.ts = _strtoi64(val.c_str(), nullptr, 10);
        } else if (key == "team") {
            long long t = _strtoi64(val.c_str(), nullptr, 10);
            if (t > 0) c.team = t;
        } else if (key == "mine") {
            c.mine = val.empty() ? -1 : atoi(val.c_str());
        } else if (key == "opp") {
            c.opp = val.empty() ? -1 : atoi(val.c_str());
        } else if (key == "roster") {
            size_t p = 0;
            while (p < val.size()) {
                size_t comma = val.find(',', p);
                if (comma == std::string::npos) comma = val.size();
                std::string id = Trim(val.substr(p, comma - p));
                if (!id.empty()) {
                    long long v = _strtoi64(id.c_str(), nullptr, 10);
                    if (v > 0) c.roster.push_back(v);
                }
                p = comma + 1;
            }
        } else if (key == "p") {
            std::vector<std::string> f;
            size_t p = 0;
            while (p <= val.size()) {
                size_t colon = val.find(':', p);
                if (colon == std::string::npos) colon = val.size();
                f.push_back(val.substr(p, colon - p));
                if (colon == val.size()) break;
                p = colon + 1;
            }
            if (f.size() >= 2) {
                long long id = _strtoi64(Trim(f[0]).c_str(), nullptr, 10);
                if (id > 0) {
                    PStat st;
                    st.pts = ParseIntOr(f[1], -1);
                    if (f.size() > 2) st.reb = ParseIntOr(f[2], -1);
                    if (f.size() > 3) st.ast = ParseIntOr(f[3], -1);
                    if (f.size() > 4) st.stl = ParseIntOr(f[4], -1);
                    if (f.size() > 5) st.blk = ParseIntOr(f[5], -1);
                    if (f.size() > 6) st.to  = ParseIntOr(f[6], -1);
                    if (f.size() > 7) st.pf  = ParseIntOr(f[7], -1);
                    if (f.size() > 8) st.min = ParseFloatOr(f[8], -1.0f);
                    c.players[id] = st;
                }
            }
        }
    }

    return true;
}

// The config is meant to be filled in before the match, so it has to survive
// the menus, the quarter breaks and long games. It is still one-shot: the DLL
// rewrites armed=0 the moment it is applied to a match of team=...
static const long long CFG_TTL_SEC = 6 * 3600;

// A calendar advance simulates dozens of matches in a row and every one of
// them walks through the save hook, so the file is parsed once per change
// instead of once per match.
static FILETIME g_cfg_wt = {0, 0};
static DWORD    g_cfg_sz = 0;
static bool     g_cfg_have = false;
static bool     g_cfg_logged = false;
static Cfg      g_cfg_store;
static void*    g_plan_model = nullptr;   // model the quarter curve belongs to

static bool ReadConfig(Cfg& c) {
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(g_cfg_path, GetFileExInfoStandard, &fa)) {
        g_cfg_have = false;
        return false;
    }
    bool same = g_cfg_have
             && fa.nFileSizeLow == g_cfg_sz
             && fa.ftLastWriteTime.dwLowDateTime  == g_cfg_wt.dwLowDateTime
             && fa.ftLastWriteTime.dwHighDateTime == g_cfg_wt.dwHighDateTime;
    if (!same) {
        Cfg tmp;
        if (!ParseConfig(tmp)) { g_cfg_have = false; g_cfg_logged = false; return false; }
        g_cfg_store = tmp;
        g_cfg_wt = fa.ftLastWriteTime;
        g_cfg_sz = fa.nFileSizeLow;
        g_cfg_have = true;
        g_cfg_logged = false;
    }
    c = g_cfg_store;

    if (!c.armed) return false;

    long long now = (long long)time(nullptr);
    if (c.ts > 0 && (now - c.ts) > CFG_TTL_SEC) {
        if (!g_cfg_logged) {
            g_cfg_logged = true;
            Log("CFG: armed but expired (%.1f h old) - ignored", (double)(now - c.ts) / 3600.0);
        }
        return false;
    }
    if (c.ts > now + 300) return false;                 // clock weirdness

    if (!g_cfg_logged) {
        g_cfg_logged = true;
        Log("CFG: armed team=%lld mine=%d opp=%d players=%d roster=%d - waiting for the match to end",
            c.team, c.mine, c.opp, (int)c.players.size(), (int)c.roster.size());
    }
    return true;
}

static void ConsumeConfig() {
    HANDLE h = CreateFileW(g_cfg_path, GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        const char* s = "armed=0\r\n";
        DWORD w = 0;
        WriteFile(h, s, (DWORD)strlen(s), &w, nullptr);
        CloseHandle(h);
    }
    g_cfg_have = false;
    g_cfg_logged = false;
    g_plan_model = nullptr;   // next match gets its own quarter curve
}

// ---------------------------------------------------------------- dict lookup
static void* DictLookup(void* dict, long long key) {
    if (g_dict_disabled || !dict || !g_try_get_value || !p_runtime_invoke) return nullptr;
    void* value = nullptr;
    void* args[2] = { &key, &value };
    void* exc = nullptr;
    p_runtime_invoke(g_try_get_value, dict, args, &exc);
    if (exc) {
        Log("DICT: exception looking up id %lld", key);
        return nullptr;
    }
    return value;
}

// Resolved lazily on the first armed match-end, when the VM is fully up and
// the calling thread is the (attached) game thread.
static void* FindSetMatchResult(void* domain);

static bool ResolveDictMethod() {
    if (g_dict_disabled) return false;
    if (g_try_get_value) return true;
    if (!p_domain_get || !p_domain_get_assemblies || !p_assembly_get_image ||
        !p_class_from_name || !p_class_get_method_from_name || !p_method_get_param ||
        !p_class_from_type) {
        return false;
    }
    void* domain = p_domain_get();
    if (!domain) return false;
    void* method = FindSetMatchResult(domain);
    if (!method) return false;
    void* dictType = p_method_get_param(method, 5);
    if (!dictType) return false;
    void* dictClass = p_class_from_type(dictType);
    if (!dictClass) return false;
    g_try_get_value = p_class_get_method_from_name(dictClass, "TryGetValue", 2);
    if (g_try_get_value) {
        g_dict_class = dictClass;
        Log("LAZY: TryGetValue %p (class %p)", g_try_get_value, dictClass);
    }
    return g_try_get_value != nullptr;
}

// Runs once during warmup: allocate an empty Dictionary<long,...> and call
// TryGetValue on it. Exercises the exact runtime-invoke path used at match end
// long before the user plays, so a bad MethodInfo shows up in the log instead
// of taking the game down mid-match.
static bool SelfTestDict() {
    if (!p_object_new || !g_dict_class || !g_try_get_value || !p_runtime_invoke) {
        Log("SELFTEST: skipped (missing symbol) - player points disabled");
        g_dict_disabled = true;
        return false;
    }
    __try {
        void* d = p_object_new(g_dict_class);
        if (!d) { Log("SELFTEST: object_new returned null"); g_dict_disabled = true; return false; }
        long long key = 1;
        void* value = (void*)0x1;
        void* args[2] = { &key, &value };
        void* exc = nullptr;
        p_runtime_invoke(g_try_get_value, d, args, &exc);
        if (exc) { Log("SELFTEST: invoke exception %p", exc); g_dict_disabled = true; return false; }
        if (value != nullptr) { Log("SELFTEST: unexpected value %p", value); g_dict_disabled = true; return false; }
        Log("SELFTEST: invoke ok (empty dict -> null)");
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("SELFTEST: EXCEPTION %08X", GetExceptionCode());
        g_dict_disabled = true;
        return false;
    }
}

// ---------------------------------------------------------------- apply
struct Item {
    void* obj;
    long long id;
    int sim;
    bool ov;
    int val;
};

static void DistributeEven(std::vector<int>& out, int budget) {
    int n = (int)out.size();
    if (n <= 0) return;
    int base = budget / n, rem = budget % n;
    for (int i = 0; i < n; i++) out[i] = base + (i < rem ? 1 : 0);
}

static void ApplySafe(void* match, short& resultA, short& resultB, void* dict) {
    Cfg c;
    if (!ReadConfig(c)) return;
    if (!match) return;

    long long idA = *(long long*)((char*)match + OFF_ID_TEAM_A);
    long long idB = *(long long*)((char*)match + OFF_ID_TEAM_B);
    if (idA != c.team && idB != c.team) return;
    bool mineIsA = (idA == c.team);
    Log("FALLBACK: match teams %lld/%lld", idA, idB);

    std::vector<Item> items;
    long long sumAll = 0;
    if (dict) {
        if (!c.roster.empty()) ResolveDictMethod();
        for (long long id : c.roster) {
            void* obj = DictLookup(dict, id);
            if (!obj) continue;
            Item it;
            it.obj = obj;
            it.id = id;
            it.sim = *(short*)((char*)obj + OFF_POINTS);
            auto pit = c.players.find(id);
            it.ov = (pit != c.players.end() && pit->second.pts >= 0);
            it.val = it.ov ? pit->second.pts : it.sim;
            items.push_back(it);
            sumAll += it.val;
        }
    }

    int sumFixed = 0;
    for (auto& it : items) if (it.ov) sumFixed += it.val;

    int target = c.mine;
    if (target < 0) target = (int)sumAll;
    if (target < sumFixed) target = sumFixed;

    std::vector<Item*> freeItems;
    for (auto& it : items) if (!it.ov) freeItems.push_back(&it);

    int budget = target - sumFixed;
    if (budget < 0) budget = 0;

    if (!freeItems.empty()) {
        int n = (int)freeItems.size();
        std::vector<int> w(n);
        long long wsum = 0;
        for (int i = 0; i < n; i++) {
            w[i] = freeItems[i]->sim > 0 ? freeItems[i]->sim : 0;
            wsum += w[i];
        }
        std::vector<int> vals(n, 0);
        if (wsum <= 0) {
            DistributeEven(vals, budget);
        } else {
            std::vector<std::pair<double,int>> frac(n);
            int used = 0;
            for (int i = 0; i < n; i++) {
                double ex = (double)budget * (double)w[i] / (double)wsum;
                int fl = (int)std::floor(ex);
                vals[i] = fl;
                used += fl;
                frac[i] = std::make_pair(ex - (double)fl, i);
            }
            int rem = budget - used;
            std::sort(frac.begin(), frac.end(),
                      [](const std::pair<double,int>& a, const std::pair<double,int>& b) {
                          return a.first > b.first;
                      });
            for (int i = 0; i < rem && i < n; i++) vals[frac[i].second]++;
        }
        for (int i = 0; i < n; i++) freeItems[i]->val = vals[i];
    }

    for (auto& it : items) {
        short v = (short)it.val;
        short cur = *(short*)((char*)it.obj + OFF_POINTS);
        if (cur != v) {
            *(short*)((char*)it.obj + OFF_POINTS) = v;
            *(bool*)((char*)it.obj + OFF_DIRTY) = true;
        }
    }

    int totalMine = 0;
    if (!items.empty()) {
        for (auto& it : items) totalMine += it.val;
    } else if (c.mine >= 0) {
        totalMine = c.mine;
    } else {
        totalMine = -1;
    }

    if (mineIsA) {
        if (totalMine >= 0) resultA = (short)totalMine;
        if (c.opp >= 0) resultB = (short)c.opp;
    } else {
        if (totalMine >= 0) resultB = (short)totalMine;
        if (c.opp >= 0) resultA = (short)c.opp;
    }

    Log("FALLBACK: apply match teams %lld/%lld mine=%d opp=%d -> A=%d B=%d items=%d",
        idA, idB, totalMine, c.opp, (int)resultA, (int)resultB, (int)items.size());
    ConsumeConfig();
}

static void Hook(void* self, void* match, bool junior,
                 short resultA, short resultB,
                 void* statsMatch, void* statsPlayers) {
    __try {
        ApplySafe(match, resultA, resultB, statsPlayers);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("EXCEPTION in SetMatchResult hook (code %08X)", GetExceptionCode());
    }
    g_orig(self, match, junior, resultA, resultB, statsMatch, statsPlayers);
}

// ---------------------------------------------------------------- model apply
// clsEstadistica stores made shots, not points:
//   points = iCanastas1 + 2*iCanastas2 + 3*iCanastas3
// so the only way to change what the scoreboard/save show is to rewrite makes.
struct MItem {
    void* est;
    long long id;
    int sim;
    bool ov;
    int val;
};

static int EstPoints(void* est) {
    int c1 = *(int*)((char*)est + OFF_EST_CAN1);
    int c2 = *(int*)((char*)est + OFF_EST_CAN2);
    int c3 = *(int*)((char*)est + OFF_EST_CAN3);
    return c1 + 2 * c2 + 3 * c3;
}

static void SetEstPoints(void* est, int pts) {
    if (pts < 0) pts = 0;
    int c1 = *(int*)((char*)est + OFF_EST_CAN1);
    int c2 = *(int*)((char*)est + OFF_EST_CAN2);
    int c3 = *(int*)((char*)est + OFF_EST_CAN3);
    int old = c1 + 2 * c2 + 3 * c3;

    int n1 = 0, n2 = 0, n3 = 0;
    if (old > 0 && pts > 0) {
        double f = (double)pts / (double)old;
        n1 = (int)std::floor((double)c1 * f + 0.5);
        n2 = (int)std::floor((double)c2 * f + 0.5);
        n3 = (int)std::floor((double)c3 * f + 0.5);
    } else if (pts > 0) {
        n2 = pts / 2;
        if (pts % 2) n1 = 1;
    }

    int diff = pts - (n1 + 2 * n2 + 3 * n3);
    int guard = 0;
    while (diff != 0 && guard++ < 10000) {
        if (diff >= 3) { n3++; diff -= 3; }
        else if (diff >= 2) { n2++; diff -= 2; }
        else if (diff == 1) { n1++; diff -= 1; }
        else if (diff == -1) {
            if (n1 > 0) { n1--; diff += 1; }
            else if (n2 > 0) { n2--; diff += 2; }
            else if (n3 > 0) { n3--; diff += 3; }
            else break;
        } else { // diff <= -2
            if (diff == -2 && n2 > 0) { n2--; diff += 2; }
            else if (n3 > 0) { n3--; diff += 3; }
            else if (n2 > 0) { n2--; diff += 2; }
            else if (n1 > 0) { n1--; diff += 1; }
            else break;
        }
    }

    int* pInt1 = (int*)((char*)est + OFF_EST_INT1);
    int* pCan1 = (int*)((char*)est + OFF_EST_CAN1);
    int* pInt2 = (int*)((char*)est + OFF_EST_INT2);
    int* pCan2 = (int*)((char*)est + OFF_EST_CAN2);
    int* pInt3 = (int*)((char*)est + OFF_EST_INT3);
    int* pCan3 = (int*)((char*)est + OFF_EST_CAN3);
    *pCan1 = n1; *pCan2 = n2; *pCan3 = n3;
    if (*pInt1 < n1) *pInt1 = n1;
    if (*pInt2 < n2) *pInt2 = n2;
    if (*pInt3 < n3) *pInt3 = n3;
}

// The box score splits rebounds into defensive/offensive, and fouls into
// defensive/offensive, while the window asks for one number. 70/30 is the
// usual basketball ratio and keeps the columns believable.
static void ApplyExtraStats(void* est, const PStat& s) {
    if (!est) return;
    if (s.reb >= 0) {
        int def = (s.reb * 7) / 10;
        *(int*)((char*)est + OFF_EST_DREB) = def;
        *(int*)((char*)est + OFF_EST_OREB) = s.reb - def;
    }
    if (s.ast >= 0) *(int*)((char*)est + OFF_EST_AST) = s.ast;
    if (s.stl >= 0) *(int*)((char*)est + OFF_EST_STL) = s.stl;
    if (s.blk >= 0) *(int*)((char*)est + OFF_EST_BLK) = s.blk;
    if (s.to  >= 0) *(int*)((char*)est + OFF_EST_TO)  = s.to;
    if (s.pf  >= 0) {
        int off = (s.pf >= 3) ? (s.pf / 3) : 0;
        *(int*)((char*)est + OFF_EST_PF_D) = s.pf - off;
        *(int*)((char*)est + OFF_EST_PF_O) = off;
    }
    float* pmin = (float*)((char*)est + OFF_EST_MIN);
    if (s.min >= 0.0f) *pmin = s.min;
    else if (s.pts > 0 && *pmin < 1.0f) *pmin = 18.0f;   // scorer who "did not play"

    Log("STATS: est %p pts=%d reb=%d ast=%d stl=%d blk=%d to=%d pf=%d min=%.1f",
        est, s.pts, s.reb, s.ast, s.stl, s.blk, s.to, s.pf, s.min);
}

static void CollectTeamPlayers(void* equipo, std::vector<MItem>& out) {
    if (!equipo) return;
    void* list = *(void**)((char*)equipo + OFF_EQ_LIST);
    if (!list && g_getJugadores) list = g_getJugadores(equipo, false);
    if (!list) return;
    void* items = *(void**)((char*)list + OFF_LIST_ITEMS);
    int size = *(int*)((char*)list + OFF_LIST_SIZE);
    if (!items || size <= 0) return;
    if (size > 200) size = 200;
    for (int i = 0; i < size; i++) {
        void* jug = *(void**)((char*)items + 0x20 + (size_t)i * 8);
        if (!jug) continue;
        void* est = *(void**)((char*)jug + OFF_JUG_EST);
        if (!est) continue;             // DNP / no stats row
        MItem it;
        it.est = est;
        it.id = *(long long*)((char*)jug + OFF_JUG_ID);
        it.sim = EstPoints(est);
        it.ov = false;
        it.val = it.sim;
        out.push_back(it);
    }
}

static void DistributeModel(std::vector<MItem*>& v, int budget, int minEach) {
    int n = (int)v.size();
    if (n <= 0) return;
    if (budget < 0) budget = 0;

    // Everybody on the floor gets at least minEach points, so players the user
    // left blank still end up with something instead of a zero. The rest still
    // follows the simulated scoring, so the stars stay on top.
    int base = 0;
    if (minEach > 0 && budget >= n) base = (minEach < budget / n) ? minEach : budget / n;
    for (int i = 0; i < n; i++) v[i]->val = base;
    int rest = budget - base * n;
    if (rest <= 0) return;

    long long wsum = 0;
    for (auto* p : v) wsum += (p->sim > 0 ? p->sim : 0);
    if (wsum <= 0) {
        int extra = rest / n, rem0 = rest % n;
        for (int i = 0; i < n; i++) v[i]->val += extra + (i < rem0 ? 1 : 0);
        return;
    }
    std::vector<std::pair<double,int>> frac(n);
    int used = 0;
    for (int i = 0; i < n; i++) {
        double ex = (double)rest * (double)(v[i]->sim > 0 ? v[i]->sim : 0) / (double)wsum;
        int fl = (int)std::floor(ex);
        v[i]->val += fl;
        used += fl;
        frac[i] = std::make_pair(ex - (double)fl, i);
    }
    int rem = rest - used;
    std::sort(frac.begin(), frac.end(),
              [](const std::pair<double,int>& a, const std::pair<double,int>& b) {
                  return a.first > b.first;
              });
    for (int i = 0; i < rem && i < n; i++) v[frac[i].second]->val++;
}

// ---------------------------------------------------------------- score plan
// The cheat does not jump the score at the final buzzer any more: it keeps a
// per-quarter curve (~25% each with a small random wobble) and pushes the model
// to that curve at every quarter end. The scoreboard, the quarter cells, the
// box score and the saved result all come from the same numbers, so the game
// looks like a normal 160-121 blowout instead of "+50 in the 4th".
static double g_plan_cum[4] = { 0.25, 0.50, 0.75, 1.00 };

static void BuildPlan(void* model) {
    if (g_plan_model == model) return;
    g_plan_model = model;
    double w[4];
    double sum = 0.0;
    for (int i = 0; i < 4; i++) {
        double j = ((double)(rand() % 1000) / 1000.0 - 0.5) * 0.10;  // +-5%
        w[i] = 0.25 + j;
        if (w[i] < 0.16) w[i] = 0.16;
        sum += w[i];
    }
    double acc = 0.0;
    for (int i = 0; i < 4; i++) {
        acc += w[i];
        g_plan_cum[i] = acc / sum;
    }
    g_plan_cum[3] = 1.0;
    Log("PLAN: weights %.3f %.3f %.3f %.3f", w[0], w[1], w[2], w[3]);
}

static int GetQuarterIndex(HMODULE ga, int* total) {
    if (total) *total = 0;
    if (!ga) return -1;
    void* cls = *(void**)((uint8_t*)ga + OFF_LINKER_CLASS);
    if (!cls) return -1;
    void* sf = *(void**)((uint8_t*)cls + 0xB8);
    if (!sf) return -1;
    int q = *(int*)((uint8_t*)sf + 0x38);
    if (total) *total = *(int*)((uint8_t*)sf + 0x4C);
    if (q < 0 || q > 8) return -1;
    return q;
}

// Returns true only when the config was applied and consumed.
// quarter < 0 means "the match is over, write the final numbers".
static bool ApplyModel(void* model, const char* where, int quarter) {
    Cfg c;
    if (!ReadConfig(c)) return false;
    if (!model) return false;

    void* eqA = *(void**)((char*)model + OFF_MODEL_EQ_A);
    void* eqB = *(void**)((char*)model + OFF_MODEL_EQ_B);
    if (!eqA || !eqB) return false;

    long long idA = *(long long*)((char*)eqA + OFF_EQ_ID);
    long long idB = *(long long*)((char*)eqB + OFF_EQ_ID);
    if (idA != c.team && idB != c.team) {
        // Calendar advances run this for every AI match on the date, so the
        // "not ours" line is throttled instead of flooding the log.
        static long long lastPair = 0;
        static unsigned seen = 0;
        long long key = idA * 1000003LL + idB;
        if (key != lastPair) { lastPair = key; seen = 1; Log("MODEL: other match %lld/%lld (want %lld, %s)", idA, idB, c.team, where); }
        else if ((++seen % 200) == 0) Log("MODEL: other match %lld/%lld skipped x%u", idA, idB, seen);
        return false;
    }

    bool wantMine = (c.mine >= 0) || !c.players.empty();
    bool wantOpp  = (c.opp >= 0);
    if (!wantMine && !wantOpp) {
        Log("MODEL: armed but empty (%s) teams %lld/%lld", where, idA, idB);
        return false;
    }

    bool final_ = (quarter < 0 || quarter >= 3);
    if (!final_ && c.mine < 0) {
        // Without a team total there is nothing to spread over the quarters:
        // wait for the buzzer so the exact player numbers are written once.
        return false;
    }

    BuildPlan(model);
    // quarter is 0-based (Q1 = 0). Anything else means "end of match".
    double frac = 1.0;
    if (!final_) frac = g_plan_cum[quarter < 0 ? 3 : quarter];

    bool mineIsA = (idA == c.team);
    std::vector<MItem> mine, opp;
    CollectTeamPlayers(mineIsA ? eqA : eqB, mine);
    CollectTeamPlayers(mineIsA ? eqB : eqA, opp);

    if (mine.empty()) {
        Log("MODEL: team %lld has no players with stats (%s)", c.team, where);
        return false;
    }

    int sumFixed = 0;
    for (auto& it : mine) {
        auto pit = c.players.find(it.id);
        if (pit != c.players.end() && pit->second.pts >= 0) {
            it.ov = true;
            // Exact numbers apply at the buzzer; on the way there the player
            // carries his share of the curve, so the box score grows evenly.
            it.val = final_ ? pit->second.pts : (int)std::floor((double)pit->second.pts * frac + 0.5);
            sumFixed += it.val;
        }
    }

    for (const auto& kv : c.players) {
        bool found = false;
        for (const auto& it : mine) if (it.id == kv.first) { found = true; break; }
        if (!found) Log("MODEL: player %lld (pts %d) is not in the model (%s)", kv.first, kv.second.pts, where);
    }

    bool haveTotal = (c.mine >= 0);
    int target = haveTotal ? (final_ ? c.mine : (int)std::floor((double)c.mine * frac + 0.5))
                           : -1;
    if (target >= 0 && target < sumFixed) target = sumFixed;

    std::vector<MItem*> freeM;
    for (auto& it : mine) if (!it.ov) freeM.push_back(&it);
    if (target >= 0) {
        // The 2-point floor only exists for the final board: while the game is
        // running the bench should still look like a bench.
        DistributeModel(freeM, target - sumFixed, final_ ? 2 : 0);
    } else if (final_) {
        for (auto* p : freeM) if (p->val < 2) p->val = 2;
    }

    if (wantOpp) {
        std::vector<MItem*> freeO;
        for (auto& it : opp) freeO.push_back(&it);
        int oppTarget = final_ ? c.opp : (int)std::floor((double)c.opp * frac + 0.5);
        DistributeModel(freeO, oppTarget, final_ ? 2 : 0);
    }

    for (auto& it : mine) SetEstPoints(it.est, it.val);
    if (wantOpp) for (auto& it : opp) SetEstPoints(it.est, it.val);

    // Rebounds/assists/steals/blocks/turnovers/fouls/minutes are only written
    // at the buzzer: the model keeps growing them during the game, and the
    // final box score has to be exactly what was typed in.
    if (final_) {
        for (auto& it : mine) {
            auto pit = c.players.find(it.id);
            if (pit == c.players.end() || !pit->second.anyStat()) continue;
            ApplyExtraStats(it.est, pit->second);
        }
    }

    int totalMine = 0, totalOpp = 0;
    for (auto& it : mine) totalMine += it.val;
    for (auto& it : opp)  totalOpp += it.val;

    if (totalMine == totalOpp && !opp.empty() && wantOpp) {
        // A tie sends the game to overtime instead of ending, so every step of
        // the curve keeps the teams apart by at least one point.
        MItem* top = &mine[0];
        for (auto& it : mine) if (it.val > top->val) top = &it;
        top->val += 1;
        SetEstPoints(top->est, top->val);
        totalMine += 1;
        Log("MODEL: tie guard +1 to player %lld", top->id);
    }

    Log("MODEL: %s q=%d teams %lld/%lld mine=%d opp=%d -> %d-%d (players %d/%d fixed %d%s)",
        where, quarter, idA, idB, c.mine, c.opp,
        mineIsA ? totalMine : totalOpp, mineIsA ? totalOpp : totalMine,
        (int)mine.size(), (int)opp.size(), sumFixed, final_ ? " final" : "");
    if (final_) ConsumeConfig();
    return final_;
}

// Called from the call-site stub that replaces
// UIPart_Simulator_Partido_Info.OnMatchQuarterEnd's "call GetPuntosLocal".
// Fires at the end of every quarter, so the curve is applied Q1..Q4 and the
// scoreboard never has to be corrected retroactively.
static int HookQuarterPoints(void* match) {
    __try {
        int total = 0;
        int q = GetQuarterIndex(g_ga, &total);
        static int lastQ = -99;
        if (q != lastQ) { lastQ = q; Log("QUARTER: q=%d total=%d", q, total); }
        if (match) ApplyModel(match, "QuarterEnd", q);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("EXCEPTION in QuarterPoints hook (code %08X)", GetExceptionCode());
    }
    return g_getPuntosLocal ? g_getPuntosLocal(match) : 0;
}

// Called from the call-site stub that replaces the live "call SaveMatch(false)"
// and the PlayMatchAuto one (instant simulation). The model is rewritten right
// before the DB rows are written, so the saved result matches the numbers.
static void HookSaveCall() {
    __try {
        void* model = g_getMatch ? g_getMatch() : nullptr;
        if (model) ApplyModel(model, "SaveMatchEnd", -1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("EXCEPTION in SaveMatch call hook (code %08X)", GetExceptionCode());
    }
    if (g_saveMatch) g_saveMatch(false);
}

// ---------------------------------------------------------------- install
// The DLL is usually mapped ~1 TB away from GameAssembly, so a direct 5-byte
// E9 cannot reach Hook (rel32 overflows). Allocate a relay+trampoline inside
// +/-2GB of the patch site; the E9 lands on the relay, and the trampoline
// replays the displaced bytes and jumps back.
static uint8_t* AllocNear(const void* target, size_t size) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t t = (uintptr_t)target;
    const uintptr_t maxDelta = 0x70000000ULL;
    for (uintptr_t delta = 0; delta <= maxDelta; delta += gran) {
        uintptr_t below = (t > delta) ? ((t - delta) & ~(uintptr_t)(gran - 1)) : 0;
        uintptr_t above = (t + delta) & ~(uintptr_t)(gran - 1);
        if (below) {
            void* p = VirtualAlloc((void*)below, size, MEM_COMMIT | MEM_RESERVE,
                                   PAGE_EXECUTE_READWRITE);
            if (p) return (uint8_t*)p;
        }
        if (above > t) {
            void* p = VirtualAlloc((void*)above, size, MEM_COMMIT | MEM_RESERVE,
                                   PAGE_EXECUTE_READWRITE);
            if (p) return (uint8_t*)p;
        }
    }
    return nullptr;
}

static bool InstallAt(HMODULE ga, uintptr_t off, const uint8_t* expect, size_t n,
                      void* hookfn, void** origfn, const char* name) {
    uint8_t* target = (uint8_t*)ga + off;
    if (n < 5 || n > 16) { Log("INSTALL %s: bad displace size %zu", name, n); return false; }
    if (memcmp(target, expect, n) != 0) {
        char hex[64] = {0};
        int p = 0;
        for (size_t i = 0; i < n && p < 60; i++)
            p += snprintf(hex + p, sizeof(hex) - p, "%02X ", target[i]);
        Log("INSTALL %s: unexpected bytes at %p: %s", name, target, hex);
        return false;
    }

    uint8_t* block = AllocNear(target, 128);
    if (!block) { Log("INSTALL %s: no executable memory near %p", name, target); return false; }

    uint8_t* relay = block;
    uint8_t* tramp = block + 64;

    // relay: jmp qword ptr [rip+0] -> hookfn
    relay[0] = 0xFF; relay[1] = 0x25;
    *(uint32_t*)(relay + 2) = 0;
    *(uint64_t*)(relay + 6) = (uint64_t)(uintptr_t)hookfn;

    // trampoline: displaced bytes + jmp qword ptr [rip+0] -> target+n
    memcpy(tramp, target, n);
    tramp[n]     = 0xFF;
    tramp[n + 1] = 0x25;
    *(uint32_t*)(tramp + n + 2) = 0;
    *(uint64_t*)(tramp + n + 6) = (uint64_t)(uintptr_t)(target + n);

    int64_t rel = (int64_t)(relay - target - 5);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        Log("INSTALL %s: relay %p out of rel32 reach from %p", name, relay, target);
        VirtualFree(block, 0, MEM_RELEASE);
        return false;
    }

    DWORD old = 0;
    if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &old)) {
        Log("INSTALL %s: VirtualProtect failed %lu", name, GetLastError());
        VirtualFree(block, 0, MEM_RELEASE);
        return false;
    }
    target[0] = 0xE9;
    *(int32_t*)(target + 1) = (int32_t)rel;
    for (size_t i = 5; i < n; i++) target[i] = 0x90;   // pad leftover bytes
    VirtualProtect(target, 16, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 16);
    FlushInstructionCache(GetCurrentProcess(), block, 128);

    *origfn = (void*)tramp;
    Log("INSTALL: %s hooked %p -> relay %p (rel %lld) hook %p tramp %p",
        name, target, relay, (long long)rel, hookfn, tramp);
    return true;
}

// Replaces a 5-byte "call target" with jmp -> stub. The stub keeps the stack
// 16-byte aligned for a normal C call (rsp is aligned at any call site by the
// x64 ABI), invokes cfunc, then jumps to cont. Volatile registers are fair game
// exactly like after a real call, and eax survives for the continuation.
static bool InstallCallSite(HMODULE ga, uintptr_t off, const uint8_t* expect,
                            void* cfunc, uintptr_t cont, const char* name) {
    uint8_t* site = (uint8_t*)ga + off;
    if (memcmp(site, expect, 5) != 0) {
        char hex[64] = {0};
        int p = 0;
        for (int i = 0; i < 5 && p < 60; i++)
            p += snprintf(hex + p, sizeof(hex) - p, "%02X ", site[i]);
        Log("INSTALL %s: unexpected call bytes at %p: %s", name, site, hex);
        return false;
    }

    uint8_t* block = AllocNear(site, 128);
    if (!block) { Log("INSTALL %s: no executable memory near %p", name, site); return false; }

    uint8_t* stub = block;
    // sub rsp, 0x20
    stub[0] = 0x48; stub[1] = 0x83; stub[2] = 0xEC; stub[3] = 0x20;
    // mov r11, cfunc
    stub[4] = 0x49; stub[5] = 0xBB;
    *(uint64_t*)(stub + 6) = (uint64_t)(uintptr_t)cfunc;
    // call r11
    stub[14] = 0x41; stub[15] = 0xFF; stub[16] = 0xD3;
    // add rsp, 0x20
    stub[17] = 0x48; stub[18] = 0x83; stub[19] = 0xC4; stub[20] = 0x20;
    // mov r10, cont
    stub[21] = 0x49; stub[22] = 0xBA;
    *(uint64_t*)(stub + 23) = (uint64_t)(uintptr_t)cont;
    // jmp r10
    stub[31] = 0x41; stub[32] = 0xFF; stub[33] = 0xE2;

    int64_t rel = (int64_t)(stub - site - 5);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        Log("INSTALL %s: stub %p out of rel32 reach from %p", name, stub, site);
        VirtualFree(block, 0, MEM_RELEASE);
        return false;
    }

    DWORD old = 0;
    if (!VirtualProtect(site, 16, PAGE_EXECUTE_READWRITE, &old)) {
        Log("INSTALL %s: VirtualProtect failed %lu", name, GetLastError());
        VirtualFree(block, 0, MEM_RELEASE);
        return false;
    }
    site[0] = 0xE9;
    *(int32_t*)(site + 1) = (int32_t)rel;
    VirtualProtect(site, 16, old, &old);
    FlushInstructionCache(GetCurrentProcess(), site, 16);
    FlushInstructionCache(GetCurrentProcess(), block, 128);

    Log("INSTALL: %s call-site %p -> stub %p (rel %lld) cfunc %p cont %p",
        name, site, stub, (long long)rel, cfunc, (void*)cont);
    return true;
}

static bool InstallHooks(HMODULE ga) {
    // SetMatchResult entry hook: last-resort fallback (dict + result args).
    static const uint8_t expSet[5] = { 0x48, 0x89, 0x5C, 0x24, 0x18 };
    // OnMatchQuarterEnd: the "call clsPartido.GetPuntosLocal" before the score text.
    static const uint8_t expQuarterCall[5] = { 0xE8, 0x67, 0xA4, 0xD7, 0xFF };
    // Live match coroutine: the "call SIMULATOR_LINKER.SaveMatch(false)" at the buzzer.
    static const uint8_t expSaveCall[5] = { 0xE8, 0xDF, 0x3B, 0xF7, 0xFF };
    // PlayMatchAuto: the "call SIMULATOR_LINKER.SaveMatch(false)" after the
    // quarter loop - this is what runs when a match is simulated instantly.
    static const uint8_t expAutoCall[5] = { 0xE8, 0x40, 0x04, 0x00, 0x00 };

    bool okSet = InstallAt(ga, OFF_SET_MATCH_RESULT, expSet, 5,
                           (void*)&Hook, (void**)&g_orig, "SetMatchResult");
    bool okQuarter = InstallCallSite(ga, OFF_QUARTER_POINTS_CALL, expQuarterCall,
                                     (void*)&HookQuarterPoints,
                                     (uintptr_t)((uint8_t*)ga + OFF_QUARTER_POINTS_NEXT),
                                     "OnMatchQuarterEnd");
    bool okSave = InstallCallSite(ga, OFF_SAVE_MATCH_CALL, expSaveCall,
                                  (void*)&HookSaveCall,
                                  (uintptr_t)((uint8_t*)ga + OFF_SAVE_MATCH_NEXT),
                                  "live SaveMatch");
    bool okAuto = InstallCallSite(ga, OFF_AUTO_SAVE_CALL, expAutoCall,
                                  (void*)&HookSaveCall,
                                  (uintptr_t)((uint8_t*)ga + OFF_AUTO_SAVE_NEXT),
                                  "auto SaveMatch");
    if (!okSet || !okQuarter || !okSave || !okAuto) {
        Log("INSTALL: result Set=%d Quarter=%d Save=%d Auto=%d",
            (int)okSet, (int)okQuarter, (int)okSave, (int)okAuto);
    }
    return okSet && okQuarter && okSave && okAuto;
}

static void* FindSetMatchResult(void* domain) {
    size_t count = 0;
    void** asms = p_domain_get_assemblies(domain, &count);
    if (!asms) return nullptr;
    for (size_t i = 0; i < count; i++) {
        void* image = p_assembly_get_image(asms[i]);
        if (!image) continue;
        void* klass = p_class_from_name(image, "", "Manager_Match");
        if (klass) {
            void* m = p_class_get_method_from_name(klass, "SetMatchResult", 6);
            if (m) return m;
        }
    }
    return nullptr;
}

static DWORD WINAPI InitThread(LPVOID) {
    Log("INIT: thread start (pid %lu)", GetCurrentProcessId());

    HMODULE ga = nullptr;
    for (int i = 0; i < 600; i++) {
        ga = GetModuleHandleW(L"GameAssembly.dll");
        if (ga) break;
        Sleep(100);
    }
    if (!ga) { Log("INIT: GameAssembly.dll not loaded"); return 0; }
    Log("INIT: GameAssembly %p", ga);
    g_ga = ga;

    HMODULE mod = ga;
    p_domain_get                 = (fn_domain_get)GetProcAddress(mod, "il2cpp_domain_get");
    p_domain_get_assemblies      = (fn_domain_get_assemblies)GetProcAddress(mod, "il2cpp_domain_get_assemblies");
    p_assembly_get_image         = (fn_assembly_get_image)GetProcAddress(mod, "il2cpp_assembly_get_image");
    p_class_from_name            = (fn_class_from_name)GetProcAddress(mod, "il2cpp_class_from_name");
    p_class_get_method_from_name = (fn_class_get_method_from_name)GetProcAddress(mod, "il2cpp_class_get_method_from_name");
    p_method_get_param           = (fn_method_get_param)GetProcAddress(mod, "il2cpp_method_get_param");
    p_class_from_type            = (fn_class_from_type)GetProcAddress(mod, "il2cpp_class_from_type");
    p_runtime_invoke             = (fn_runtime_invoke)GetProcAddress(mod, "il2cpp_runtime_invoke");
    p_thread_attach              = (fn_thread_attach)GetProcAddress(mod, "il2cpp_thread_attach");
    p_object_new                 = (fn_object_new)GetProcAddress(mod, "il2cpp_object_new");

    if (!p_domain_get || !p_domain_get_assemblies || !p_assembly_get_image ||
        !p_class_from_name || !p_class_get_method_from_name || !p_method_get_param ||
        !p_class_from_type || !p_runtime_invoke) {
        Log("INIT: missing il2cpp exports");
        return 0;
    }

    // Do not touch the VM here: it is not initialized yet at DLL load time.
    // The dict method is resolved lazily from the game thread on the first
    // armed match-end, where the runtime is guaranteed to be live.
    g_saveMatch      = (SaveMatch_t)((uint8_t*)ga + OFF_SAVE_MATCH);
    g_getPuntosLocal = (GetPuntosLocal_t)((uint8_t*)ga + OFF_GET_PUNTOS_LOCAL);
    g_getMatch       = (GetMatch_t)((uint8_t*)ga + OFF_GET_MATCH);
    g_getJugadores   = (GetJugadores_t)((uint8_t*)ga + OFF_GET_JUGADORES);
    g_hasMatchEnded  = (HasMatchEnded_t)((uint8_t*)ga + OFF_HAS_MATCH_ENDED);

    if (!InstallHooks(ga)) return 0;
    Log("INIT: ready (model hooks + lazy il2cpp)");

    // Warmup: once the VM is up, resolve the dict method from this thread so
    // the log proves the metadata path works before the first real match.
    for (int i = 0; i < 24 && !g_try_get_value; i++) {
        Sleep(5000);
        void* domain = p_domain_get ? p_domain_get() : nullptr;
        if (!domain) continue;
        if (p_thread_attach) p_thread_attach(domain);
        if (ResolveDictMethod()) { Log("WARMUP: resolved"); SelfTestDict(); break; }
        Log("WARMUP: resolve failed (attempt %d)", i + 1);
    }
    return 0;
}

// ---------------------------------------------------------------- dllmain
BOOL APIENTRY DllMain(HMODULE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        InitializeCriticalSection(&g_log_cs);
        g_log_cs_ready = true;
        InitPaths();
        Log("DLL attach");
        HANDLE th = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    return TRUE;
}
