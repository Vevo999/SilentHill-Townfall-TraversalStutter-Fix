// TownfallStutterFix: proxy dsound.dll para SILENT HILL: Townfall (Unreal Engine 5.6).
//
// 1.16: ajustes por maquina (processador, RAM, VRAM, FPS, tela) em vez de fixos; em 8 threads, 48+ GB e 16+ GB de VRAM ficam iguais aos da 1.15.
// 1.15: 3 threads de frente (eram 2) e 3 de fundo; coleta de lixo com metade do tempo por quadro.
// 1.14: o passo igualado vale tambem para o giro no mouse; cache de leitura maior (4 GB com 48 GB de RAM ou mais) e registro do que o jogo rele do disco; memoria de texturas virtuais volta ao normal.
// 1.13: iguala tambem o passo do movimento (FApp::DeltaTime), que variava mesmo com a entrega lisa; memoria de texturas virtuais dobrada.
// 1.12: a previsao nao faz mais tentativas nem se desliga: o par inicio<->entrega e observado direto e o atraso entra aos poucos.
// 1.12: esconde os picos so nas travessias (carga alta de CPU), com uma folga de 1,5 ms na entrega que entra e sai aos poucos; F7 liga e desliga.
// 1.11: a calibracao da previsao julga pelo peso do ciclo de 5 e nao pelo desvio total (na 1.10 ela recusou o par certo e ficou desligada); mapa de navegacao gerado um bloco por vez; F7 suaviza a recuperacao depois de um pico (desligado de fabrica).
// 1.10: a previsao nao confunde mais um trecho pesado com perda do par; threads de fundo do Direct3D contidas em jogo.
// 1.9: a coleta de pedidos de textura virtual (o que pesa 1 quadro em 5) roda dividida em 4 tarefas; um quadro que ja comecou atrasado nao recebe mais o atraso da previsao; a copia de pilha do diagnostico nao pode mais ler fora da pilha.
// 1.8: troca de area mais fatiada; a previsao comeca pelo par que deu certo antes.
// 1.7: foge da faixa de FPS em que a tela VRR mostra os quadros fora do ritmo; diagnostico dos engasgos pela entrega, sem desmontar pilhas.
// 1.6: preve o quadro pesado e adia o inicio dos outros antes de ler o controle, em vez de segurar o quadro pronto.
// 1.5: ritmo de entrega (Present) para o modo livre, com tecla F9; teste guiado do quadro pesado (F10).
// 1.4.2: sair do jogo antes de 90 s nao conta mais como crash (o jogo sai por TerminateProcess); a tecla do limite vale tambem no modo seguro.
// 1.4.1: diagnostico de pilhas desligado por padrao e protegido (a 1.4 fechou o jogo ao desmontar uma pilha).
// 1.4: tecla para limitar o FPS em jogo e amostragem que separa o trabalho de cada quadro do ciclo de 5.
// 1.3: varredura de texturas menos frequente (um quadro pesado a cada 5) e registro por quadro do tempo de cada thread.
// 1.2: cenas nao esperam mais a thread de audio do FMOD, DLSS reaproveitado nos cortes, diagnostico mais fino.
// 1.1: threads de PSO contidas durante o jogo + diagnostico de pilhas so durante travadas.
// Nao altera codigo do jogo: troca so ponteiros na tabela de importacao (IAT) do exe
// (PeekMessageW, ReadFile, VirtualFree e duas funcoes do FMOD Studio) e fala com o console de CVars do motor.
// Se o exe mudar e o console nao for reconhecido, nada e aplicado e o log avisa.
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <tlhelp32.h>
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <algorithm>

#define VERSION "1.16"
#ifndef FRONT_MIN
#define FRONT_MIN 8       // threads de processador para reservar uma thread de frente a mais
#endif
#ifndef TBENCH
#define TBENCH 0
#endif
static HMODULE g_self, g_exe;
static std::wstring g_dir;              // pasta da DLL, com barra no fim
static LARGE_INTEGER g_freq, g_t0;
static double nowSec() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return double(t.QuadPart - g_t0.QuadPart) / g_freq.QuadPart; }

// ---------------------------------------------------------------- log
// As linhas vao para a memoria e uma thread propria grava: o jogo nunca espera o disco.
static SRWLOCK g_logLock = SRWLOCK_INIT;
static std::string g_logBuf;
static HANDLE g_logFile = INVALID_HANDLE_VALUE;
static decltype(&VirtualFree) g_realVirtualFree = VirtualFree;
static decltype(&ReadFile) g_realReadFile = ReadFile;
static decltype(&PeekMessageW) g_realPeek = PeekMessageW;

static void logf(const char* fmt, ...) {
    char b[1200]; int n = snprintf(b, 32, "[%9.2fs] ", nowSec());
    va_list a; va_start(a, fmt); vsnprintf(b + n, sizeof b - n - 2, fmt, a); va_end(a);
    strcat(b, "\r\n");
    AcquireSRWLockExclusive(&g_logLock); g_logBuf += b; ReleaseSRWLockExclusive(&g_logLock);
}
static void flushLog() {
    std::string s;
    AcquireSRWLockExclusive(&g_logLock); s.swap(g_logBuf); ReleaseSRWLockExclusive(&g_logLock);
    DWORD w; if (!s.empty() && g_logFile != INVALID_HANDLE_VALUE) WriteFile(g_logFile, s.data(), (DWORD)s.size(), &w, nullptr);
}

// ---------------------------------------------------------------- arquivos e ini
static bool readAll(const std::wstring& p, std::string& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = GetFileSize(h, nullptr), r = 0; out.assign(n, 0);
    bool ok = n == 0 || (::ReadFile(h, &out[0], n, &r, nullptr) && r == n);
    CloseHandle(h); return ok;
}
static bool writeAll(const std::wstring& p, const std::string& s) {   // troca atomica: nunca deixa arquivo pela metade
    std::wstring t = p + L".tfix.tmp";
    HANDLE h = CreateFileW(t.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0; bool ok = WriteFile(h, s.data(), (DWORD)s.size(), &w, nullptr) && w == s.size(); CloseHandle(h);
    if (ok) ok = MoveFileExW(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
    if (!ok) DeleteFileW(t.c_str());
    return ok;
}
static std::string trim(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
typedef std::vector<std::pair<std::string, std::string>> Items;
static std::map<std::string, Items> g_ini;
static void loadIni(const std::string& txt) {
    std::string sec; size_t p = 0;
    if (txt.compare(0, 3, "\xEF\xBB\xBF") == 0) p = 3;
    while (p < txt.size()) {
        size_t e = txt.find('\n', p); if (e == std::string::npos) e = txt.size();
        std::string l = trim(txt.substr(p, e - p)); p = e + 1;
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[' && l.back() == ']') { sec = lower(l.substr(1, l.size() - 2)); continue; }
        size_t c = l.find(" ;"); if (c != std::string::npos) l = trim(l.substr(0, c));
        size_t q = l.find('='); if (q == std::string::npos) continue;
        g_ini[sec].push_back({trim(l.substr(0, q)), trim(l.substr(q + 1))});
    }
}
static std::string opt(const char* s, const char* k, const char* def) {
    for (auto& i : g_ini[s]) if (lower(i.first) == k) return i.second;
    return def;
}
static double optn(const char* s, const char* k, double def) { std::string v = opt(s, k, ""); return v.empty() ? def : atof(v.c_str()); }

// ---------------------------------------------------------------- hardware e "auto"
static uint64_t g_vramMB; static DWORD g_cpus; static uint64_t g_ramMB;
static void detectHw() {
    SYSTEM_INFO si; GetSystemInfo(&si); g_cpus = si.dwNumberOfProcessors;
    MEMORYSTATUSEX m{sizeof m}; GlobalMemoryStatusEx(&m); g_ramMB = m.ullTotalPhys >> 20;
    for (int i = 0; i < 16; i++) {
        char k[160]; snprintf(k, sizeof k, "SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}\\%04d", i);
        uint64_t v = 0; DWORD n = sizeof v;
        if (RegGetValueA(HKEY_LOCAL_MACHINE, k, "HardwareInformation.qwMemorySize", RRF_RT_REG_QWORD, nullptr, &v, &n) == ERROR_SUCCESS)
            g_vramMB = std::max<uint64_t>(g_vramMB, v >> 20);
    }
}
// Vazio = deixar o valor do jogo.
static std::string resolveAuto(const std::string& name, const std::string& v) {
    if (lower(v) != "auto") return v;
    std::string n = lower(name); uint64_t gb = (g_vramMB + 512) / 1024;
    if (n == "r.streaming.poolsize") return gb < 10 ? "" : std::to_string(std::min<uint64_t>(gb * 1024 / 2, 16000));
    if (n == "r.rendertargetpoolmin") return gb >= 16 ? "4096" : gb >= 12 ? "2048" : gb >= 8 ? "1024" : "";
    if (n == "r.nanite.streaming.streamingpoolsize") return gb >= 12 ? "1024" : gb >= 10 ? "768" : "";
    if (n == "r.pso.evictiontime") return g_ramMB >= 15000 ? "0" : "300";
    if (n == "s.iodispatchercachesizemb") return g_ramMB >= 48000 ? "4096" : g_ramMB >= 24000 ? "1024" : "256";
    if (n == "rhi.transientallocator.garbagecollectlatency") return gb >= 16 ? "300" : gb >= 12 ? "100" : "";      // guarda VRAM: pouca VRAM fica como no jogo
    if (n == "rhi.transientallocator.buffercachesize") return gb >= 12 ? "128" : "";
    if (n == "rhi.transientallocator.texturecachesize") return gb >= 12 ? "256" : "";
    if (n == "r.ngx.framesuntilfeaturedestruction") return gb >= 16 ? "200000" : gb >= 12 ? "20000" : gb >= 8 ? "1200" : "";
    if (n == "s.iodispatcherbuffermemorymb") return g_ramMB >= 15000 ? "64" : "";
    if (n == "r.vt.numgathertasks") return g_cpus >= 8 ? "6" : g_cpus >= 6 ? "4" : "2";
    if (n == "s.iodispatcherdecompressionworkercount") return g_cpus < 8 ? "" : std::to_string(std::min<DWORD>(g_cpus / 2, 6));
    return "";
}

// ---------------------------------------------------------------- Engine.ini (CVars que o motor so le ao abrir)
static const char* const BEG = "; TownfallStutterFix begin";
static const char* const END_ = "; TownfallStutterFix end";
static void engineIni(bool enable) {
    wchar_t la[MAX_PATH]; if (!GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) return;
    std::wstring dir = std::wstring(la) + L"\\Townfall\\Saved\\Config\\Windows", path = dir + L"\\Engine.ini";
    std::string old; bool had = readAll(path, old);
    if (!had && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) { logf("engine.ini: nao deu para ler, nada mudou"); return; }
    if (old.size() >= 2 && ((uint8_t)old[0] == 0xFF || (uint8_t)old[0] == 0xFE)) { logf("engine.ini: arquivo em UTF-16, nada mudou"); return; }
    std::string s = old; size_t b = s.find(BEG);
    if (b != std::string::npos) {
        size_t e = s.find(END_, b);
        if (e == std::string::npos) { logf("engine.ini: bloco incompleto, nada mudou"); return; }
        e += strlen(END_); while (e < s.size() && (s[e] == '\r' || s[e] == '\n')) e++;
        s.erase(b, e - b);
    }
    int n = 0;
    if (enable) {
        std::string blk;
        for (auto& i : g_ini["startupcvars"]) { std::string v = resolveAuto(i.first, i.second); if (!v.empty()) { blk += i.first + "=" + v + "\r\n"; n++; } }
        std::string nav; for (auto& i : g_ini["startupnav"]) if (!i.second.empty()) { nav += i.first + "=" + i.second + "\r\n"; n++; }
        if (!nav.empty()) nav = "[/Script/NavigationSystem.RecastNavMesh]\r\n" + nav;
        if (n) {
            if (!s.empty() && s.back() != '\n') s += "\r\n";
            s += std::string(BEG) + "\r\n[SystemSettings]\r\n" + blk + nav + END_ + "\r\n";
        }
    }
    if (s == old) { logf("engine.ini: ja estava certo (%d ajustes)", n); return; }
    if (trim(s).empty()) { DeleteFileW(path.c_str()); logf("engine.ini: removido (so tinha as linhas do mod)"); return; }
    if (had && b == std::string::npos) CopyFileW(path.c_str(), (path + L".tfix.bak").c_str(), TRUE);
    DWORD at = GetFileAttributesW(path.c_str());
    if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_READONLY)) { logf("engine.ini: somente leitura, nada mudou"); return; }
    if (!had) for (const wchar_t* d : {L"\\Townfall", L"\\Townfall\\Saved", L"\\Townfall\\Saved\\Config", L"\\Townfall\\Saved\\Config\\Windows"}) CreateDirectoryW((std::wstring(la) + d).c_str(), nullptr);
    if (writeAll(path, s)) logf("engine.ini: %d ajustes de abertura gravados", n); else logf("engine.ini: falha ao gravar (erro %lu)", GetLastError());
}

// ---------------------------------------------------------------- protecao contra crash
static int g_safe; static std::wstring g_guard; static std::atomic<bool> g_guardOk{false};
static void guardWrite(int n) { writeAll(g_guard, "c" + std::to_string(n)); }   // "c": contagem da 1.4.2 em diante, a antiga incluia saidas normais
static void guardStart() {
    g_guard = g_dir + L"TownfallStutterFix.guard";
    if (!optn("crashguard", "enable", 1)) return;
    std::string s; int n = readAll(g_guard, s) && s[0] == 'c' ? atoi(s.c_str() + 1) : 0;
    g_safe = n >= 4 ? 2 : n >= 2 ? 1 : 0;
    guardWrite(n + 1);
    if (g_safe) logf("MODO SEGURO %d: o jogo fechou cedo %d vezes seguidas. Para tentar tudo de novo, apague TownfallStutterFix.guard", g_safe, n);
}

// ---------------------------------------------------------------- console do motor
// Slots conferidos no Townfall-Win64-Shipping.exe (UE 5.6), iguais aos do Hellraiser: Revival.
enum { SLOT_FIND = 24, VAR_FLAGS = 3, VAR_SET = 21, VAR_GETFLOAT = 25 };
static const uint32_t SETBY_CONSOLE = 0x0E000000;
static uint8_t *g_text, *g_textEnd; static void** g_singleton;
typedef void* (*FindFn)(void*, const wchar_t*); typedef uint32_t (*FlagsFn)(void*);
typedef void (*SetFn)(void*, const wchar_t*, uint32_t, uint64_t); typedef float (*FloatFn)(void*);
static bool inText(const void* p) { return p >= g_text && p < g_textEnd; }
static bool match(const uint8_t* p, const short* pat, size_t n) { for (size_t i = 0; i < n; i++) if (pat[i] >= 0 && p[i] != pat[i]) return false; return true; }

static void findText() {
    auto nt = (IMAGE_NT_HEADERS*)((uint8_t*)g_exe + ((IMAGE_DOS_HEADER*)g_exe)->e_lfanew); auto s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) if (!memcmp(s[i].Name, ".text", 6)) { g_text = (uint8_t*)g_exe + s[i].VirtualAddress; g_textEnd = g_text + s[i].Misc.VirtualSize; }
}
static bool findConsole() {
    // IConsoleManager::SetupSingleton: push rbx; sub rsp,30; xor ebx,ebx; cmp [Singleton],rbx; jne; lea rcx,[rsp+20]; new FConsoleManager (0x1F0 bytes, alinhamento 16)
    static const short pat[] = {0x40,0x53,0x48,0x83,0xEC,0x30,0x33,0xDB,0x48,0x39,0x1D,-1,-1,-1,-1,0x75,-1,0x48,0x8D,0x4C,0x24,0x20,
                                0x48,0xC7,0x44,0x24,0x20,0xF0,0x01,0x00,0x00,0xC7,0x44,0x24,0x28,0x10,0x00,0x00,0x00};
    const size_t N = sizeof pat / sizeof *pat; uint8_t* hit = nullptr; int hits = 0;
    if (!g_text) return false;
    for (uint8_t* p = g_text; p + N < g_textEnd; p++) {
        p = (uint8_t*)memchr(p, 0x40, g_textEnd - N - p); if (!p) break;
        if (match(p, pat, N)) { hit = p; hits++; }
    }
    if (hits != 1) { logf("console: assinatura achada %d vezes (esperado 1); o jogo mudou, CVars desligadas", hits); return false; }
    int32_t rel; memcpy(&rel, hit + 11, 4); g_singleton = (void**)(hit + 15 + rel);
    logf("console: Singleton em +0x%llx", (unsigned long long)((uint8_t*)g_singleton - (uint8_t*)g_exe));
    return true;
}
static void* consoleMgr() {
    if (!g_singleton) return nullptr;
    void* m = *g_singleton; if (!m) return nullptr;
    // FindConsoleVariable comeca chamando o slot 25 (FindConsoleObject): confere antes de usar
    static const short pat[] = {0x40,0x53,0x48,0x83,0xEC,0x20,0x48,0x8B,0x01,0xFF,0x90,0xC8,0x00,0x00,0x00};
    void** vt = *(void***)m; static void** okVt; if (vt == okVt) return m;
    if (!inText(vt[SLOT_FIND]) || !match((uint8_t*)vt[SLOT_FIND], pat, sizeof pat / sizeof *pat)) { logf("console: funcao inesperada, CVars desligadas"); g_singleton = nullptr; return nullptr; }
    okVt = vt; return m;
}
static void* findVar(const std::string& n) {
    void* m = consoleMgr(); if (!m) return nullptr;
    std::wstring w(n.begin(), n.end()); void* v = ((FindFn)(*(void***)m)[SLOT_FIND])(m, w.c_str());
    if (!v) return nullptr;
    void** vt = *(void***)v; return inText(vt[VAR_SET]) && inText(vt[VAR_GETFLOAT]) && inText(vt[VAR_FLAGS]) ? v : nullptr;
}
static float getF(void* v) { return ((FloatFn)(*(void***)v)[VAR_GETFLOAT])(v); }
static uint32_t flagsOf(void* v) { return ((FlagsFn)(*(void***)v)[VAR_FLAGS])(v); }
static void setV(void* v, const std::string& s) { std::wstring w(s.begin(), s.end()); ((SetFn)(*(void***)v)[VAR_SET])(v, w.c_str(), SETBY_CONSOLE, 0); }

struct Var { std::string name, value; void* v = nullptr; float want = 0; bool keep = false, ceded = false, dynamic = false; int restored = 0; };
static std::vector<Var> g_vars, g_pending;
static void applyPending(bool last) {
    std::vector<Var> rest;
    for (auto& p : g_pending) {
        void* v = findVar(p.name);
        if (!v) { if (last) logf("cvar %s: nao existe neste jogo", p.name.c_str()); else rest.push_back(p); continue; }
        if (flagsOf(v) & 4) { logf("cvar %s: so muda ao abrir (valor %g)", p.name.c_str(), getF(v)); continue; }
        float o = getF(v); setV(v, p.value); p.v = v; p.want = getF(v);
        logf("cvar %s: %g -> %g", p.name.c_str(), o, p.want); g_vars.push_back(p);
    }
    g_pending.swap(rest);
}
static void watch(const char* when) {
    std::string l; for (auto& i : g_ini["watch"]) { void* v = findVar(i.first); char b[160]; if (v) snprintf(b, sizeof b, "%s=%g ", i.first.c_str(), getF(v)); else snprintf(b, sizeof b, "%s=? ", i.first.c_str()); l += b; if (l.size() > 700) { logf("valores (%s): %s", when, l.c_str()); l.clear(); } }
    if (!l.empty()) logf("valores (%s): %s", when, l.c_str());
}
static void recheck() {
    for (auto& p : g_vars) {
        if (p.ceded || p.dynamic) continue;
        float f = getF(p.v); if (fabsf(f - p.want) <= 1e-4f * std::max(1.f, fabsf(p.want))) continue;
        if (p.keep) { setV(p.v, p.value); if (p.restored++ < 3) logf("cvar %s: o jogo mudou para %g, voltou para %g", p.name.c_str(), f, p.want); }
        else { p.ceded = true; logf("cvar %s: outro mod ou o jogo mudou para %g, fica assim", p.name.c_str(), f); }
    }
}

// ---------------------------------------------------------------- quadro a quadro (thread do jogo)
static std::atomic<uint64_t> g_readBytes{0};
static std::atomic<uint64_t> g_asyncFrees{0}, g_asyncFreeBytes{0};
static std::atomic<bool> g_consoleReady{false};
static std::string g_cvarDump; static std::atomic<bool> g_cvarReady{false};
static DWORD g_gameTid; static bool g_dumpOn; static std::atomic<uint32_t> g_frameNo{0};
static std::atomic<uint64_t> g_frameStart{0};           // QPC do inicio do quadro atual (0 = ainda nao)
static std::atomic<bool> g_gameplay{false};             // ja houve um carregamento e nao esta carregando agora
static double g_hitchMs = 25, g_sumSec = 60; static int g_hitchLeft = 300;
static std::atomic<float> g_avgMs{0};                   // ritmo recente, para o diagnostico
static std::vector<float> g_frames; static int g_spikes;
struct Tok { double t; uint64_t b; };
static struct { bool on, active; double pct, hold, busyMB, until; void* v; float orig; } g_cap;
static struct { bool on, loading; double fixedMs, actorsMs, loadMs, smoothSince; Var *a, *b; } g_bud;

// Os tempos por quadro foram ajustados a ~100 FPS. Com menos FPS ha menos quadros por segundo e a area nova chegaria tarde:
// o tempo cresce na mesma proporcao, ate o valor do proprio jogo. Ate 12,5 ms por quadro (80 FPS) nada muda.
struct Scaled { const char* name; double top; Var* v; double base; };
static Scaled g_scaled[] = {{"s.unregistercomponentstimelimit", 1, nullptr, 0}, {"gc.incrementalgctimeperframe", 0.002, nullptr, 0}, {"p.chaos.asyncphysicsstatetask.timebudgetms", 3, nullptr, 0},
    {"wp.runtime.updatestreamingstatetimelimit", 3, nullptr, 0}, {"s.adaptiveaddtoworld.addtoworldtimeslicemax", 4, nullptr, 0}};
static double g_scale = 1;
static double scaleFor(double ms) { return ms <= 12.5 ? 1 : std::min(ms / 10.5, 4.0); }
static double scaled(double base, double top) { return base >= top ? base : std::min(base * g_scale, top); }
static void setBudget(bool loading) {
    char s[32]; g_bud.loading = loading; if (!g_bud.on) return;
    if (g_bud.a) { snprintf(s, sizeof s, "%g", loading ? g_bud.loadMs : scaled(g_bud.fixedMs, 2)); setV(g_bud.a->v, s); }
    if (g_bud.b) { snprintf(s, sizeof s, "%g", loading ? g_bud.loadMs : scaled(g_bud.actorsMs, 2)); setV(g_bud.b->v, s); }
}
static void scaleFind() {
    for (auto& x : g_scaled) { x.v = nullptr; for (auto& p : g_vars) if (lower(p.name) == x.name) { x.v = &p; x.base = atof(p.value.c_str()); p.dynamic = true; } }
}
static void scaleTick(double t) {                        // na thread do jogo, 1 vez por segundo, so em jogo
    static double last; if (!g_bud.on || t - last < 1 || g_bud.loading || !g_gameplay || g_avgMs <= 0) return; last = t;
    double f = scaleFor(g_avgMs); if (std::abs(f - g_scale) < 0.15 && !(f == 1 && g_scale != 1 && g_avgMs < 11.5)) return;
    static int said; g_scale = f; setBudget(false); char b[32];
    for (auto& x : g_scaled) if (x.v && !x.v->ceded) { snprintf(b, sizeof b, "%g", scaled(x.base, x.top)); setV(x.v->v, b); }
    if (said++ < 10) logf("carregamento em jogo: tempo por quadro x%.2f (ritmo de %.1f ms)", f, (double)g_avgMs);
}
static struct { int key, idx; std::vector<int> fps; void* v; float orig; } g_lim;    // idx 0 = sem limite do mod
static int g_vrrTop; static bool g_vrrOn; static float g_vrrOrig;       // teto na tela VRR, ver vrrGuard
static DWORD WINAPI beeps(void* n) { for (intptr_t i = 0; i < (intptr_t)n; i++) { Beep(880, 90); Sleep(70); } return 0; }
static void limiterKey() {
    if (!g_lim.key || g_lim.fps.empty()) return;
    static bool was; bool down = GetAsyncKeyState(g_lim.key) & 0x8000, hit = down && !was; was = down; if (!hit) return;
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); if (pid != GetCurrentProcessId()) return;
    if (!g_lim.v && !(g_lim.v = findVar("t.MaxFPS"))) return;
    if (!g_lim.idx) g_lim.orig = g_vrrOn ? g_vrrOrig : getF(g_lim.v);
    g_lim.idx = (g_lim.idx + 1) % ((int)g_lim.fps.size() + 1); int f = g_lim.idx ? g_lim.fps[g_lim.idx - 1] : (int)g_lim.orig;
    setV(g_lim.v, std::to_string(f)); logf("limite: t.MaxFPS=%d (%s)", f, g_lim.idx ? "ligado pela tecla" : "valor do jogo");
    HANDLE h = CreateThread(nullptr, 0, beeps, (void*)(intptr_t)(g_lim.idx + 1), 0, nullptr); if (h) CloseHandle(h);   // 1 bipe = livre, 2 = primeiro limite...
}
// ---------------------------------------------------------------- ritmo de entrega
// Um quadro em cada 5 chega ~2 ms atrasado na entrega e o seguinte sai ~2 ms cedo, mesmo com a thread do jogo cravada.
// Segura so o quadro adiantado ate o ritmo medio recente (no maximo MaxMs). O alvo e um pouco mais rapido que a media, entao a espera nao acumula.
struct Pres { float t, in, out, wait, delay, lat; uint32_t count; float shown; };   // chegada (s), intervalo de chegada, entregue, espera, atraso no inicio, inicio->entrega (ms); contador e hora da ultima exibicao, relativa a chegada (ms)
static std::atomic<bool> g_abStart{false}; static std::atomic<double> g_lastPres{0}, g_presT{0};
static struct { std::atomic<bool> on{false}; bool have; double maxMs, lead; double T, lastIn, lastOut, reset, lastHold; } g_pace;
static std::vector<Pres> g_pres; static SRWLOCK g_presLock = SRWLOCK_INIT; static HANDLE g_presFile = INVALID_HANDLE_VALUE; static size_t g_presMax;
static struct { std::atomic<int> step{-1}; double sum[5]; int n; uint64_t frame; } g_ab; static SRWLOCK g_abLock = SRWLOCK_INIT;
static double nowMs() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (q.QuadPart - g_t0.QuadPart) * 1000.0 / g_freq.QuadPart; }
static void waitUntil(double target) {
    static thread_local HANDLE tm = CreateWaitableTimerExW(nullptr, nullptr, 2 /* alta resolucao */, TIMER_ALL_ACCESS);
    double left = target - nowMs();
    if (tm && left > 0.8) { LARGE_INTEGER d; d.QuadPart = -(LONGLONG)((left - 0.6) * 10000); if (SetWaitableTimer(tm, &d, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(tm, 20); }
    while (nowMs() < target) YieldProcessor();
}
// Previsao: o quadro pesado cai sempre na mesma posicao de um ciclo de 5. Os outros comecam um pouco depois, ainda antes de o jogo
// ler mouse e controle: chegam no mesmo ritmo do pesado sem que a imagem pronta fique esperando. O par inicio<->entrega e achado por tentativa e so fica se melhorar.
// Esconder os picos so nas travessias. Travessia = processador ocupado com carga (CPU do processo acima de g_hide.cores), porque leitura de disco e constante neste jogo.
// Enquanto dura, e por mais holdMs, a entrega acumula aos poucos (3% por quadro) uma folga de ate ms: um quadro atrasado gasta a folga em vez de aparecer. Depois a folga e devolvida, tambem aos poucos.
// O passo e a mediana dos ultimos intervalos, entao o FPS medio nao muda. Fora das travessias nada e segurado alem do ajuste fino normal.
static struct { std::atomic<bool> on{false}; std::atomic<double> until{0}; int key; double ms, cores, holdMs; int count, all, in; double hist[24], lv; int n; } g_hide;
static void hideLoad(double now, double cores) {                      // uma vez por quadro, na thread do jogo
    static double c[4]; static int i; c[i++ & 3] = cores; double m = (c[0] + c[1] + c[2] + c[3]) / 4;
    static double med; if (!med) med = m; med += cores > med ? 0.01 : -0.01;      // mediana corrente: o normal deste processador
    if (m > (g_hide.cores > 0 ? g_hide.cores : med * 1.3)) { if (now > g_hide.until) g_hide.count++; g_hide.until = now + g_hide.holdMs; }
}
static double hideTarget(double v, double in, double lastOut, double lastHold) {       // hora de entregar, ou 0 para o ajuste normal
    auto& h = g_hide; if (in > 60) { h.n = 0; h.lv = 0; return 0; }
    double t[24]; int k = std::min(h.n, 24); std::copy(h.hist, h.hist + k, t); h.hist[h.n++ % 24] = in; if (h.n > 4800) h.n -= 2400;
    if (k < 24) return 0;
    h.lv += (std::min(std::max(lastHold, 0.0), 8.0) - h.lv) * 0.15;
    double b = h.on && v < h.until ? h.ms : 0; if (!b && h.lv <= 0.6) return 0;
    std::nth_element(t, t + 12, t + 24); double step = t[12] * (1 + std::min(std::max((b - h.lv) * 0.02, -0.03), 0.03));
    return std::min(lastOut + step, v + (b ? h.ms + 0.5 : std::max(1.0, h.lv)));
}
static struct { bool on; double maxMs; std::atomic<uint32_t> n{0}; std::atomic<double> tick[64]; std::atomic<float> delay[5]; std::atomic<bool> act{false}; } g_pre;
static struct { uint32_t p; bool have; int64_t off, alt; int altN; double level, d[5]; int dn[5]; double lastLat; float lastDelay; } g_cal;
// Medido na tela do usuario (240 Hz com VRR): entre ~115 e ~145 FPS a tela mostra quadros iguais como 6 e 10 ms alternados; em 104-110 nao.
// So em jogo, e so quando o FPS passaria do teto: abaixo dele nada muda. No menu e no carregamento volta ao valor do jogo.
static void vrrGuard(double t) {
    static double last; if (g_vrrTop < 30 || t - last < 0.5) return; last = t; if (g_lim.idx || g_cap.on) return;
    if (!g_lim.v && !(g_lim.v = findVar("t.MaxFPS"))) return;
    float now = getF(g_lim.v); bool want = g_gameplay;
    if (want && (now <= 0 || now > g_vrrTop + 0.5f)) { g_vrrOrig = now; setV(g_lim.v, std::to_string(g_vrrTop)); if (!g_vrrOn) logf("tela: em jogo o FPS fica ate %d, fora da faixa em que a tela oscila (era %.0f)", g_vrrTop, now); g_vrrOn = true; }
    else if (!want && g_vrrOn) { if (fabsf(now - g_vrrTop) < 0.5f) setV(g_lim.v, std::to_string((int)g_vrrOrig)); g_vrrOn = false; }
}
static double cycleWeight() { double lo = *std::min_element(g_cal.d, g_cal.d + 5), hi = *std::max_element(g_cal.d, g_cal.d + 5); return hi - lo; }   // peso do quadro pesado (ms)
// Sem tentativas e sem desligar: so observa. Em 4 sessoes gravadas (5 min de jogo) a entrega sempre foi do ultimo quadro iniciado, 4 a 7 ms antes, e a posicao pesada nunca mudou.
// Mesmo assim o par e conferido o tempo todo: so troca se 60 quadros seguidos apontarem outro. O atraso muda no maximo 0,1 ms por vez, entao nem a entrada nem um acerto aparecem.
// Em dois casos outro ja decide a hora de cada quadro e segurar a entrega so atrapalha: geracao de quadros (DLSS/FSR entregam mais quadros do que o jogo inicia)
// e VSync numa tela de taxa fixa (um quadro que perde a atualizacao espera a proxima inteira). A DLL percebe pelos numeros e so observa. O passo do movimento continua.
static std::atomic<double> g_refresh{0};                 // ms por atualizacao da tela do jogo, 0 = nao sei
static std::atomic<int> g_yield{0};
struct Boss { int n, hits; uint32_t ticks; int genN, vsN, state;
    int feed(uint32_t tick, double in, bool vsync, double refresh) {       // 0 = ritmo nosso, 1 = geracao de quadros, 2 = VSync em tela fixa
        if (!n) ticks = tick;
        if (vsync && refresh > 0) { double k = in / refresh, w = std::round(k); if (w >= 1 && std::abs(k - w) < 0.1) hits++; }
        if (++n < 120) return state;
        double ratio = n / (double)std::max<uint32_t>(tick - ticks, 1); int now = ratio > 1.4 ? 1 : vsync && refresh > 0 && hits > n * 0.75 ? 2 : 0;
        genN = now == 1 ? genN + 1 : 0; vsN = now == 2 ? vsN + 1 : 0; n = hits = 0;
        if (genN >= 2) state = 1; else if (vsN >= 3) state = 2; else if (!now) state = 0;
        return state;
    } };
static void bossTick(double v, double in, bool vsync) {
    static Boss b; if (in > 60) { b.n = b.hits = 0; return; }
    int s = b.feed(g_pre.n, in, vsync, g_refresh); if (s == g_yield) return; g_yield = s; static int said; if (said++ < 12) logf("ritmo: %s", s == 1 ? "geracao de quadros ligada, a entrega fica com ela" : s == 2 ? "VSync em tela de taxa fixa, a entrega fica com a tela" : "entrega de novo com o mod");
    if (s) { g_pre.act = false; for (auto& x : g_pre.delay) x = 0; }
}
static void findRefresh() {                              // thread de servico, de vez em quando: a janela pode mudar de tela
    HWND w = GetForegroundWindow(); DWORD pid = 0; GetWindowThreadProcessId(w, &pid); if (!w || pid != GetCurrentProcessId()) return;
    MONITORINFOEXW mi{}; mi.cbSize = sizeof mi; DEVMODEW dm{}; dm.dmSize = sizeof dm;
    if (!GetMonitorInfoW(MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST), &mi) || !EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) || dm.dmDisplayFrequency < 24) return;
    double ms = 1000.0 / dm.dmDisplayFrequency; if (std::abs(ms - g_refresh) > 0.01) { g_refresh = ms; logf("tela: %lu Hz, %lux%lu", dm.dmDisplayFrequency, dm.dmPelsWidth, dm.dmPelsHeight); }
}
// O que a tela mostrou, por faixa de FPS: separa "o jogo entregou torto" de "a tela mostrou torto" em qualquer monitor. So mede.
static struct { double last; uint32_t cnt; int n[40], bad[40], out[40]; } g_scr;
static void screenNote(uint32_t cnt, double at, double T, double given) {
    auto& s = g_scr; if (cnt == s.cnt) return;
    if (cnt == s.cnt + 1 && s.last > 0 && T > 2 && T < 40 && g_gameplay) { int b = std::min(39, (int)(1000 / T / 10)); double d = at - s.last; if (d > 0 && d < 100) { s.n[b]++; if (std::abs(d - T) > T * 0.16) s.bad[b]++; if (std::abs(given - T) > T * 0.16) s.out[b]++; } }
    s.cnt = cnt; s.last = at;
}
static void screenSummary() {
    auto& s = g_scr; std::string o; char b[80];
    for (int i = 0; i < 40; i++) if (s.n[i] >= 200) { snprintf(b, sizeof b, " %d-%d FPS: %d%% (jogo %d%%);", i * 10, i * 10 + 9, 100 * s.bad[i] / s.n[i], 100 * s.out[i] / s.n[i]); o += b; }
    if (!o.empty()) logf("tela: quadros mostrados fora do ritmo%s", o.c_str()); memset(s.n, 0, sizeof s.n); memset(s.bad, 0, sizeof s.bad); memset(s.out, 0, sizeof s.out);
}
static void predict(double v, double in, double T) {         // uma vez por entrega, sempre na mesma thread
    auto& c = g_cal; uint32_t p = ++c.p; c.lastLat = 0; c.lastDelay = 0; if (!g_pre.on) return;
    if (!g_pace.on || g_ab.step >= 0 || g_yield) { g_pre.act = false; return; }
    if (in > 60 || T < 3 || T > 40) return;                   // carregamento ou pausa: nao aprende, mas guarda o que ja sabe
    uint32_t now = g_pre.n; int k = 0; while (k < 8 && v - g_pre.tick[(now - k) & 63] < 1) k++;
    int64_t o = (int64_t)p - (int64_t)(now - k);
    if (!c.have) { c.have = true; c.off = o; c.altN = 0; }
    else if (o == c.off) c.altN = 0;
    else { if (o != c.alt) { c.alt = o; c.altN = 0; } if (++c.altN >= 60) { logf("previsao: contagem de quadros mudou em %lld, acertada sem desligar", (long long)(o - c.off)); c.off = o; c.altN = 0; for (int i = 0; i < 5; i++) c.dn[i] = 0; } }
    uint32_t n = (uint32_t)((int64_t)p - c.off); double lat = v - g_pre.tick[n & 63]; int q = n % 5;
    if (lat <= 0 || lat > 8 * T) return;
    c.lastLat = lat; c.lastDelay = g_pre.delay[q];
    if (!c.dn[0] && !c.dn[1] && !c.dn[2] && !c.dn[3] && !c.dn[4]) c.level = lat - c.d[q];
    double e = lat - c.d[q] - c.level; c.level += 0.1 * std::min(std::max(e, -3.0), 3.0);
    if (c.dn[q] < 12) c.dn[q]++;
    c.d[q] += std::min(std::max(e, -1.5), 1.5) / std::max(4, c.dn[q]);
    double m = 0; for (double x : c.d) m += x / 5; for (double& x : c.d) x -= m; c.level += m;
    double top = *std::max_element(c.d, c.d + 5), want = std::min(top - c.d[q], g_pre.maxMs), cur = g_pre.delay[q];
    g_pre.delay[q] = (float)(cur + std::min(std::max(want - cur, -0.1), 0.1)); g_pre.act = true;
}
static void preStart() {                                 // primeira leitura de mensagens do quadro: nada de entrada foi lido ainda
    if (!g_pre.act) return;
    uint32_t n = g_pre.n; double d = g_pre.delay[(n + 1) % 5], T = g_avgMs, now = nowMs();
    // Sem atraso extra, este ponto chega T menos o atraso do quadro anterior depois do inicio dele. O que passar disso (com folga) sai do atraso de agora.
    if (T > 0) d -= std::max(0.0, now - g_pre.tick[n & 63] - (T - g_pre.delay[n % 5]) - 0.7);
    if (d > 0.05 && d < 8) waitUntil(now + d);
}
static void pacePresent(void* sc, bool vsync) {
    double v = nowMs(), in = v - g_pace.lastIn, r = v; bool first = !g_pace.lastIn; g_pace.lastIn = v; uint32_t cnt = 0; float shown = 0;
    { struct { UINT pc, pr, sr; LARGE_INTEGER q, g; } st{}; if (((HRESULT(STDMETHODCALLTYPE*)(void*, void*))(*(void***)sc)[16])(sc, &st) >= 0 && st.q.QuadPart) { cnt = st.pc; shown = (float)((st.q.QuadPart - g_t0.QuadPart) * 1000.0 / g_freq.QuadPart - v); } }
    if (first) { g_pace.lastOut = v; return; }
    if (in > 60 || g_pace.T <= 0) { g_pace.T = 0; g_pace.reset = v; if (in < 60) g_pace.T = in; }      // carregamento ou pausa: recomeca a media
    else g_pace.T += (std::min(std::max(in, g_pace.T * 0.5), g_pace.T * 1.5) - g_pace.T) / (v - g_pace.reset < 500 ? 8 : 32);
    bossTick(v, in, vsync); if (cnt) screenNote(cnt, v + shown, g_pace.T, v - g_pace.lastOut);
    predict(v, in, g_pace.T); g_presT = g_pace.T; g_lastPres = v;
    if (g_pace.on && g_pace.T > 2 && g_pace.T < 40 && v - g_pace.reset > 500 && g_ab.step < 0 && !g_yield) {
        double target = std::min(g_pace.lastOut + g_pace.T * (1 - g_pace.lead), v + g_pace.maxMs);
        if (double h = hideTarget(v, in, g_pace.lastOut, g_pace.lastHold)) target = h;
        if (target > v) { waitUntil(target); r = nowMs(); }
    }
    g_pace.lastHold = r - v;
    Pres x{(float)(v / 1000), (float)in, (float)(r - g_pace.lastOut), (float)(r - v), g_cal.lastDelay, (float)g_cal.lastLat, cnt, shown}; g_pace.lastOut = r;
    if (TryAcquireSRWLockExclusive(&g_presLock)) { if (g_pres.size() < 20000) g_pres.push_back(x); ReleaseSRWLockExclusive(&g_presLock); }
    AcquireSRWLockExclusive(&g_abLock); g_ab.frame++; if (in < 60) { g_ab.sum[g_ab.frame % 5] += in; g_ab.n++; } ReleaseSRWLockExclusive(&g_abLock);
}
typedef HRESULT(STDMETHODCALLTYPE* PresentFn)(void*, UINT, UINT); typedef HRESULT(STDMETHODCALLTYPE* Present1Fn)(void*, UINT, UINT, const void*);
typedef HRESULT(STDMETHODCALLTYPE* SwapHwndFn)(void*, void*, HWND, const void*, const void*, void*, void**); typedef HRESULT(STDMETHODCALLTYPE* SwapFn)(void*, void*, void*, void**);
static PresentFn g_rPresent; static Present1Fn g_rPresent1; static SwapHwndFn g_rSwapHwnd; static SwapFn g_rSwap; static thread_local int t_inPresent;
static HRESULT STDMETHODCALLTYPE hkPresent(void* sc, UINT i, UINT f) { if (!t_inPresent && !(f & 1)) pacePresent(sc, i > 0); t_inPresent++; HRESULT h = g_rPresent(sc, i, f); t_inPresent--; return h; }
static HRESULT STDMETHODCALLTYPE hkPresent1(void* sc, UINT i, UINT f, const void* q) { if (!t_inPresent && !(f & 1)) pacePresent(sc, i > 0); t_inPresent++; HRESULT h = g_rPresent1(sc, i, f, q); t_inPresent--; return h; }
template <class F> static bool slot(void* obj, int n, F hook, F* real) {
    void** vt = *(void***)obj; if (vt[n] == (void*)hook) return true; if (*real) return false;      // uma classe so: a primeira
    DWORD old; if (!VirtualProtect(&vt[n], 8, PAGE_READWRITE, &old)) return false;
    *real = (F)vt[n]; InterlockedExchangePointer(&vt[n], (void*)hook); VirtualProtect(&vt[n], 8, old, &old); return true;
}
static SRWLOCK g_scLock = SRWLOCK_INIT;
static void gotSwap(void* sc) {
    AcquireSRWLockExclusive(&g_scLock);
    static bool said; bool a = slot(sc, 8, hkPresent, &g_rPresent), b = slot(sc, 22, hkPresent1, &g_rPresent1);
    if (!said) { said = true; logf("ritmo: entrega dos quadros %s (%s)", a && b ? "sob controle" : "nao pode ser controlada", g_pace.on ? "ligado, F9 desliga" : "desligado"); g_pace.have = a; }
    ReleaseSRWLockExclusive(&g_scLock);
}
static HRESULT STDMETHODCALLTYPE hkSwapHwnd(void* f, void* q, HWND w, const void* d, const void* fs, void* o, void** out) { HRESULT h = g_rSwapHwnd(f, q, w, d, fs, o, out); if (h >= 0 && out && *out) gotSwap(*out); return h; }
static HRESULT STDMETHODCALLTYPE hkSwap(void* f, void* q, void* d, void** out) { HRESULT h = g_rSwap(f, q, d, out); if (h >= 0 && out && *out) gotSwap(*out); return h; }
static void paceInit() {                                 // na thread de servico: fora do carregador, antes da janela do jogo existir
    HMODULE m = GetModuleHandleW(L"dxgi.dll"); auto mk = m ? (HRESULT(WINAPI*)(REFIID, void**))(void*)GetProcAddress(m, "CreateDXGIFactory1") : nullptr;
    static const GUID F2 = {0x50c83a1c, 0xe072, 0x4c48, {0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0}}; void* f = nullptr;
    if (!mk || mk(F2, (void**)&f) < 0 || !f) { logf("ritmo: DXGI nao respondeu, entrega dos quadros fica como no jogo"); return; }
    slot(f, 10, hkSwap, &g_rSwap); slot(f, 15, hkSwapHwnd, &g_rSwapHwnd);      // tabela da classe, vale para a fabrica do jogo; a nossa fica viva de proposito
}
static bool keyHit(int key, bool& was) {
    bool down = key && (GetAsyncKeyState(key) & 0x8000), hit = down && !was; was = down; if (!hit) return false;
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid); return pid == GetCurrentProcessId();
}
static void beepN(int n) { HANDLE h = CreateThread(nullptr, 0, beeps, (void*)(intptr_t)n, 0, nullptr); if (h) CloseHandle(h); }
static int g_paceKey, g_abKey;
static void paceKey() {
    static bool was; if (!keyHit(g_paceKey, was) || !g_pace.have) return;
    g_pace.on = !g_pace.on; for (auto& x : g_pre.delay) x = 0; logf("ritmo: %s pela tecla", g_pace.on ? "ligado" : "desligado"); beepN(g_pace.on ? 2 : 1);
}
static void hideKey() {
    static bool was; if (!keyHit(g_hide.key, was) || !g_pace.have) return;
    g_hide.on = !g_hide.on; logf("esconder picos nas travessias: %s pela tecla", g_hide.on ? "ligado" : "desligado"); beepN(g_hide.on ? 2 : 1);
}
// Teste guiado: muda um efeito por vez por 3 s, mede o quadro pesado e devolve o valor. "peso" = maior menos menor media das 5 posicoes.
static const struct { const char *name, *val; } AB[] = {
    {"", ""}, {"r.Lumen.ScreenProbeGather", "0"}, {"r.Lumen.Reflections.Allow", "0"}, {"r.LumenScene.SurfaceCache.CardCapturesPerFrame", "1"}, {"r.VolumetricFog", "0"}, {"r.VolumetricCloud", "0"},
    {"", ""}, {"r.SkyLight.RealTimeReflectionCapture", "0"}, {"r.SkyLight.RealTimeReflectionCapture.TimeSlice.SkyCloudCubeFacePerFrame", "2"}, {"r.ShadowQuality", "0"}, {"r.Shadow.MaxNumPointShadowCacheUpdatesPerFrame", "-1"}, {"r.Shadow.MaxNumSpotShadowCacheUpdatesPerFrame", "-1"},
    {"", ""}, {"a.URO.Enable", "0"}, {"r.TextureStreaming", "0"}, {"r.Streaming.MaxNumTexturesToStreamPerFrame", "0"}, {"r.VT.EnableFeedback", "0"}, {"r.AllowOcclusionQueries", "0"},
    {"", ""}, {"r.DistanceFieldAO", "0"}, {"r.Lumen.TranslucencyVolume.Enable", "0"}, {"r.Lumen.AsyncCompute", "0"}, {"r.Lumen.ScreenProbeGather.RadianceCache.NumProbesToTraceBudget", "50"}, {"", ""}};
static void abTick(double t) {
    static bool was; static double at; static void* v; static float orig; static int phase; int k = g_ab.step;
    if (k < 0) { if (g_abStart.exchange(false) || (keyHit(g_abKey, was) && g_pace.have)) { logf("teste: inicio, %d medidas", (int)(sizeof AB / sizeof *AB)); beepN(1); g_ab.step = 0; phase = 0; } return; }
    if (phase == 0) { v = AB[k].name[0] ? findVar(AB[k].name) : nullptr; if (AB[k].name[0] && !v) { logf("teste: %s nao existe", AB[k].name); phase = 3; } else { if (v) { orig = getF(v); setV(v, AB[k].val); } at = t; phase = 1; } }
    if (phase == 1 && t - at > 0.7) { AcquireSRWLockExclusive(&g_abLock); memset(g_ab.sum, 0, sizeof g_ab.sum); g_ab.n = 0; ReleaseSRWLockExclusive(&g_abLock); at = t; phase = 2; }
    else if (phase == 2 && t - at > 2.3) {
        double m[5], lo = 1e9, hi = 0, all = 0; AcquireSRWLockExclusive(&g_abLock); int n = g_ab.n; for (int i = 0; i < 5; i++) { m[i] = g_ab.sum[i] * 5 / std::max(n, 1); lo = std::min(lo, m[i]); hi = std::max(hi, m[i]); all += m[i] / 5; } ReleaseSRWLockExclusive(&g_abLock);
        if (v) { char b[32]; snprintf(b, sizeof b, "%g", orig); setV(v, b); }
        logf("teste: peso %.2f ms, media %.2f ms, %s%s%s (era %g)", hi - lo, all, v ? AB[k].name : "sem mudanca", v ? "=" : "", v ? AB[k].val : "", v ? orig : 0.f); at = t; phase = 4;
    }
    if (phase == 3 || (phase == 4 && t - at > 0.4)) { phase = 0; if (k + 1 < (int)(sizeof AB / sizeof *AB)) g_ab.step = k + 1; else { g_ab.step = -1; g_dumpOn = true; logf("teste: fim"); beepN(3); } }
}

// Lista o valor de todas as CVars cujo nome aparece no exe: serve para achar o que o jogo configurou diferente.
static void dumpCvars() {
    static const uint8_t *p, *end; static std::string out; static bool done; if (done) return;
    if (!p) {
        auto nt = (IMAGE_NT_HEADERS*)((uint8_t*)g_exe + ((IMAGE_DOS_HEADER*)g_exe)->e_lfanew); auto sc = IMAGE_FIRST_SECTION(nt);
        for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) if (!memcmp(sc[i].Name, ".rdata", 7)) { p = (uint8_t*)g_exe + sc[i].VirtualAddress + 2; end = p + sc[i].Misc.VirtualSize - 256; }
        if (!p) { done = true; return; }
    }
    double t = nowSec(); int n = 0;                                  // no maximo ~0,3 ms por quadro
    for (; p < end; p += 2) {
        if (!(++n & 1023) && nowSec() - t > 0.0003) return;
        auto w = (const wchar_t*)p; if (w[-1] || w[0] > 127 || !isalpha(w[0])) continue;
        int k = 0, dots = 0; while (k < 100 && w[k] && w[k] < 128 && (isalnum(w[k]) || w[k] == '.' || w[k] == '_')) dots += w[k++] == '.';
        if (k < 100 && !w[k] && k > 3 && dots) { std::string nm(w, w + k); if (void* v = findVar(nm)) { char b[160]; snprintf(b, sizeof b, "%s=%g\r\n", nm.c_str(), getF(v)); out += b; } if (nowSec() - t > 0.0003) { p += 2 * k; return; } }
        if (k) p += 2 * (k - 1);
    }
    done = true; logf("cvars: lista pronta (%zu KB)", out.size() >> 10); g_cvarDump.swap(out); g_cvarReady = true;
}
static double monitorHz() { DEVMODEW d{}; d.dmSize = sizeof d; return EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &d) && d.dmDisplayFrequency > 1 ? d.dmDisplayFrequency : 60; }
static void setCap(bool on) {
    if (!g_cap.v) return;
    if (on) {
        g_cap.orig = getF(g_cap.v); double base = g_cap.orig > 1 ? g_cap.orig : monitorHz();
        setV(g_cap.v, std::to_string((int)std::max(30.0, base * g_cap.pct / 100)));
    } else setV(g_cap.v, std::to_string((int)g_cap.orig));
    g_cap.active = on;
}
static void vtSummary(); static void stepSummary(); static void readSummary(); static std::atomic<bool> g_rdDue{false};   // o resumo de leitura sai na thread de servico
static void summary(double t, double span) {
    if (g_frames.size() < 10) { g_frames.clear(); return; }
    std::vector<float> f = g_frames; g_frames.clear(); std::sort(f.begin(), f.end());
    double sum = 0; int hit = 0; for (float x : f) { sum += x; hit += x > g_hitchMs; }
    size_t k = std::max<size_t>(1, f.size() / 100); double low = 0; for (size_t i = f.size() - k; i < f.size(); i++) low += f[i];
    logf("resumo %.0f s: %zu quadros, media %.2f ms (%.0f fps), 1%% low %.0f fps, p99 %.2f ms, travadas > %.0f ms: %d, picos acima do ritmo: %d, pior %.1f ms, liberacoes em 2o plano %llu (%llu MB)",
         span, f.size(), sum / f.size(), 1000 * f.size() / sum, 1000 * k / low, f[f.size() * 99 / 100], g_hitchMs, hit, g_spikes, f.back(),
         (unsigned long long)g_asyncFrees, (unsigned long long)(g_asyncFreeBytes >> 20)); g_spikes = 0; vtSummary(); stepSummary(); g_rdDue = true;
    if (g_pre.on && g_cal.have) logf("previsao: %s, peso do ciclo %.2f ms, atraso no inicio %.1f %.1f %.1f %.1f %.1f ms", g_pre.act ? "ligada" : "parada", cycleWeight(), (float)g_pre.delay[0], (float)g_pre.delay[1], (float)g_pre.delay[2], (float)g_pre.delay[3], (float)g_pre.delay[4]);
    if (g_readBytes) { static uint64_t lr; uint64_t rb = g_readBytes; logf("disco: %.0f MB/s, RTSS %s", (rb - lr) / 1048576.0 / span, GetModuleHandleW(L"RTSSHooks64.dll") ? "ligado no jogo" : "nao"); lr = rb; }
    screenSummary(); if (g_hide.all) logf("travessias: %d no periodo, %d%% dos quadros, esconder picos %s", g_hide.count, 100 * g_hide.in / g_hide.all, g_hide.on ? "ligado" : "desligado"); g_hide.count = g_hide.all = g_hide.in = 0;
}
// So leitura: quantos resultados de textura virtual o motor recolheu em cada quadro e quantos ficaram na fila (anel de 8).
// O endereco sai da propria instrucao que decide "ler 1" ou "ler ate 8"; se ela nao estiver no lugar, nao mede nada.
static struct { const volatile uint32_t* pend; bool tried; uint32_t head; int hist[4], phN[5]; double phSum[5], q; int n; } g_vt;
static void vtTick(uint64_t frame) {
    auto& v = g_vt;
    if (!v.tried) {
        v.tried = true; auto p = (uint8_t*)g_exe + 0x1759be3; int32_t d; if (p + 6 > g_textEnd || p[0] != 0x39 || p[1] != 0x05) { logf("texturas virtuais: exe diferente, sem medida"); return; }
        memcpy(&d, p + 2, 4); v.pend = (const volatile uint32_t*)(p + 6 + d); v.head = v.pend[2]; return;
    }
    if (!v.pend) return; uint32_t h = v.pend[2], got = (h - v.head) & 7; v.head = h; if (!g_gameplay) return;
    v.hist[std::min(got, 3u)]++; v.phSum[frame % 5] += got; v.phN[frame % 5]++; v.q += v.pend[0]; v.n++;
}
static void vtSummary() {
    auto& v = g_vt; if (v.n < 100) return; double a[5]; for (int i = 0; i < 5; i++) a[i] = v.phSum[i] / std::max(v.phN[i], 1);
    logf("texturas virtuais: lidos por quadro 0/1/2/3+: %d/%d/%d/%d, media por posicao do ciclo %.2f %.2f %.2f %.2f %.2f, fila media %.1f", v.hist[0], v.hist[1], v.hist[2], v.hist[3], a[0], a[1], a[2], a[3], a[4], v.q / v.n);
    memset(v.hist, 0, sizeof v.hist); memset(v.phN, 0, sizeof v.phN); memset(v.phSum, 0, sizeof v.phSum); v.q = 0; v.n = 0;
}
static void hookFmod();
static void recordFrame(double ms, uint64_t bytes);
static std::atomic<uint32_t> g_msgs{0};
static void onFrame() {
    static double last, first, lastSum, lastCheck, lastTry, lastSample; static uint64_t frame, lastBytes, winBytes, lastCyc, lastTsc; static int stage;
    double t = nowSec(); ULONG64 cyc = 0; QueryThreadCycleTime(GetCurrentThread(), &cyc); uint64_t tsc = __rdtsc();
    if (!frame++) { first = last = lastSum = lastCheck = lastSample = t; lastCyc = cyc; lastTsc = tsc; g_gameTid = GetCurrentThreadId(); logf("jogo: primeiro quadro na thread %lu", g_gameTid); return; }
    double ms = (t - last) * 1000; last = t;
    LARGE_INTEGER q; QueryPerformanceCounter(&q); g_frameStart = q.QuadPart;
    static double avg = 0; static bool prevSpike = false;   // pico: bem acima do ritmo recente, mesmo abaixo de HitchMs
    if (ms < 250) { bool sp = avg > 0 && ms > avg * 1.45 && ms > avg + 3; if (sp && !prevSpike) g_spikes++; prevSpike = sp; avg = avg ? avg + (ms - avg) / (sp ? 200 : 30) : ms; g_avgMs = (float)avg; }
    { static ULONG64 lp; ULONG64 pc = 0; QueryProcessCycleTime(GetCurrentProcess(), &pc); if ((lp || TBENCH) && tsc > lastTsc && ms < 250 && (g_gameplay || TBENCH)) { hideLoad(nowMs(), TBENCH ? 9.0 : double(pc - lp) / double(tsc - lastTsc)); g_hide.all++; if (nowMs() < g_hide.until) g_hide.in++; } lp = pc; }
    double busy = tsc > lastTsc ? 100.0 * double(cyc - lastCyc) / double(tsc - lastTsc) : 0; lastCyc = cyc; lastTsc = tsc;
    uint64_t rb = g_readBytes; uint64_t dr = rb - lastBytes; lastBytes = rb; recordFrame(ms, dr); g_frameNo.fetch_add(1); vtTick(g_frameNo);

    if (stage == 0) {                                   // espera o motor terminar de subir
        if (t - first > 3 && frame > 60 && g_consoleReady && g_safe < 2 && consoleMgr()) {
            watch("jogo"); applyPending(false); hookFmod(); lastTry = t; stage = 1;
            for (auto& p : g_vars) { std::string n = lower(p.name); if (n == "s.asyncloadingtimelimit") g_bud.a = &p; else if (n == "s.levelstreamingactorsupdatetimelimit") g_bud.b = &p; }
            if (g_bud.on) scaleFind();
            if (g_bud.on) { for (Var* p : {g_bud.a, g_bud.b}) if (p) p->dynamic = true; setBudget(false); }
            if (g_cap.on) { g_cap.v = findVar("t.MaxFPS"); logf("TraversalCap: %s", g_cap.v ? "ligado" : "t.MaxFPS nao achado"); }
        }
    } else if (stage == 1 && t - lastTry > 30) {        // CVars de modulos que sobem depois. g_vars pode realocar: refaz os ponteiros
        applyPending(true); hookFmod(); stage = 2; watch("com o mod"); g_bud.a = g_bud.b = nullptr;
        for (auto& p : g_vars) { std::string n = lower(p.name); if (n == "s.asyncloadingtimelimit") g_bud.a = &p; else if (n == "s.levelstreamingactorsupdatetimelimit") g_bud.b = &p; }
            if (g_bud.on) scaleFind();
    }
    if (ms > 1000) logf("bloqueado: %.2f s sem quadro (tela de carregamento), %llu MB lidos", ms / 1000, (unsigned long long)(dr >> 20));
    else {
        g_frames.push_back((float)ms);
        if (ms > g_hitchMs && g_hitchLeft > 0) { g_hitchLeft--; logf("travada: %.1f ms, thread do jogo ocupada %.0f%%, %.1f MB lidos no quadro", ms, busy, dr / 1048576.0); }
    }
    if (stage) {
        // Neste jogo a tela de carregamento aparece como quadros de 0,3 a 0,6 s, nunca como 1 s inteiro parado.
        if (ms > 250) { if (!g_bud.loading) { setBudget(true); logf("carregamento: inicio (quadro de %.0f ms)", ms); } g_gameplay = false; g_bud.smoothSince = t; }
        else if (g_bud.loading) { if (ms > 50) g_bud.smoothSince = t; if (t - g_bud.smoothSince > 1) { setBudget(false); g_gameplay = true; logf("carregamento: fim"); } }
        if (g_cap.on && g_cap.v) {
            winBytes += dr;
            if (t - lastSample >= 0.25) { if (winBytes > g_cap.busyMB * 1048576) g_cap.until = t + g_cap.hold; winBytes = 0; lastSample = t; }
            if (!g_cap.active && t < g_cap.until) setCap(true); else if (g_cap.active && t >= g_cap.until) setCap(false);
        }
        limiterKey(); paceKey(); hideKey(); vrrGuard(t); scaleTick(t); if (stage == 2) { abTick(t); if (g_dumpOn) dumpCvars(); }
        if (t - lastCheck > 5 && g_ab.step < 0) { recheck(); lastCheck = t; }
    }
    if (t - lastSum > g_sumSec) { summary(t, t - lastSum); lastSum = t; }
    if (!g_guardOk && t - first > 90) g_guardOk = true;
}

// ---------------------------------------------------------------- passo do movimento
// A entrega sai em passos iguais, mas o motor move o mundo pelo intervalo entre os INICIOS dos quadros, que varia (a previsao inclusive adia alguns). O resultado e tremor com frametime liso.
// O motor calcula FApp::DeltaTime (agora - anterior), depois esvazia a fila de mensagens e so entao usa o valor. Aqui, nesse meio, ele vira o ritmo recente mais 10% do que falta acertar:
// a soma dos passos continua igual ao tempo real (diferenca maxima de 6 ms). Nada espera: nao muda FPS nem resposta. Os enderecos saem de duas instrucoes conferidas no exe.
static struct { bool on, tried; double* dt; int okN, n; double h[5], debt, lastRaw, lastOut, vRaw, vOut; int vN; } g_step;
static uint8_t* ripTarget(size_t at, std::initializer_list<int> pre) {
    auto p = (uint8_t*)g_exe + at; if (p < g_text || p + pre.size() + 4 > g_textEnd) return nullptr;
    size_t i = 0; for (int b : pre) if (p[i++] != b) return nullptr;
    int32_t d; memcpy(&d, p + i, 4); return p + i + 4 + d;
}
static double stepNext(double x) {                       // x e o resultado em ms
    auto& g = g_step; if (x > 40 || x < 1) { double y = std::max(0.1, x + g.debt); g.debt = x + g.debt - y; g.n = 0; return y; }
    g.h[g.n++ % 5] = x; if (g.n > 1000) g.n -= 500; if (g.n < 5) { double y = std::max(x * 0.5, x + g.debt * 0.1); g.debt += x - y; return y; }
    double t[5]; std::copy(g.h, g.h + 5, t); std::sort(t, t + 5); double T = (t[1] + t[2] + t[3]) / 3;
    double y = T + (g.debt + x - T) * 0.1, rest = g.debt + x - y;
    if (rest > 6) y += rest - 6; else if (rest < -6) y += rest + 6;
    y = std::max(y, T * 0.5); g.debt += x - y; return y;
}
static void stepSmooth(double tickMs) {
    auto& g = g_step; if (!g.on) return;
    if (!g.tried) {
        g.tried = true; auto a = ripTarget(0x172d873, {0xF2, 0x0F, 0x11, 0x05}), b = ripTarget(0x169597e, {0x48, 0x8B, 0x05});
        MEMORY_BASIC_INFORMATION mi{}; bool ok = a && a == b && !((uintptr_t)a & 7) && VirtualQuery(a, &mi, sizeof mi) && (mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY));
        g.dt = ok ? (double*)a : nullptr; logf("movimento: %s", ok ? "passo do jogo achado" : "exe diferente, passo fica como no jogo");
    }
    if (!g.dt) return;
    double x = *g.dt * 1000;                             // so mexe depois de 60 quadros em que o valor bate com o relogio
    g.okN = x > 0 && std::abs(x - tickMs) < 4 + tickMs * 0.3 ? std::min(g.okN + 1, 60) : std::max(g.okN - 5, 0);
    if (g.okN < 60 && !(g.okN > 30 && g.lastOut > 0)) { g.debt = 0; g.n = 0; g.lastOut = 0; return; }
    if (!g_pace.on || !g_gameplay || g_ab.step >= 0) { g.lastOut = 0; if (std::abs(g.debt) > 0.01 && x < 40) { double y = std::max(x * 0.5, x + g.debt * 0.1); g.debt += x - y; *g.dt = y / 1000; } return; }
    double y = stepNext(x); *g.dt = y / 1000;
    if (g.lastOut > 0 && x < 40) { g.vRaw += std::abs(x - g.lastRaw); g.vOut += std::abs(y - g.lastOut); g.vN++; }
    g.lastRaw = x; g.lastOut = y;
}
// O giro no mouse nao usa DeltaTime: usa os pontos andados desde o quadro anterior, que tambem crescem e encolhem com o intervalo entre os inicios.
// Os pontos do quadro sao divididos na mesma proporcao do passo; o que sobra vai para o quadro seguinte. Nenhum ponto se perde. O controle nao passa por aqui.
struct Axis { double left, in; long out; void begin() { left += in - out; in = 0; out = 0; } long add(long v, double f) { in += v; long o = lround((left + in) * f); long g = o - out; out = o; return g; } };
static struct { bool on; double f; Axis x, y; HRAWINPUT last; long rx, ry, gx, gy; } g_mouse{false, 1};
static void mouseBegin() {                               // antes de a fila de mensagens do quadro ser lida
    auto& m = g_mouse; if (!m.on) return; m.x.begin(); m.y.begin(); m.f = 1; m.last = nullptr;
    auto& g = g_step; if (!g.dt || g.okN < 60 || g.lastOut <= 0 || !g_pace.on || !g_gameplay || g_ab.step >= 0) return;
    double x = *g.dt * 1000; if (x < 1 || x > 40 || x == g.lastOut) return;      // valor antigo: o motor ainda nao calculou o deste quadro
    auto keep = g; double y = stepNext(x), all = x + keep.debt; g = keep;
    if (all > 0.5) m.f = std::min(std::max(y / all, 0.5), 1.5);
}
static UINT(WINAPI* g_realRaw)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
static UINT WINAPI hkRaw(HRAWINPUT h, UINT cmd, LPVOID p, PUINT sz, UINT hd) {
    UINT n = g_realRaw(h, cmd, p, sz, hd); auto& m = g_mouse; auto r = (RAWINPUT*)p;
    if (!m.on || !p || cmd != RID_INPUT || n == (UINT)-1 || n < sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE) || r->header.dwType != RIM_TYPEMOUSE || (r->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) || GetCurrentThreadId() != g_gameTid) return n;
    auto& a = r->data.mouse; if (!a.lLastX && !a.lLastY) return n;
    if (h != m.last || a.lLastX != m.rx || a.lLastY != m.ry) { m.last = h; m.rx = a.lLastX; m.ry = a.lLastY; m.gx = m.x.add(a.lLastX, m.f); m.gy = m.y.add(a.lLastY, m.f); }   // o motor pode ler o mesmo evento duas vezes
    a.lLastX = m.gx; a.lLastY = m.gy; return n;
}
static void stepSummary() {
    auto& g = g_step; if (g.vN > 100) logf("movimento: passo entre quadros variava %.2f ms, ficou %.2f ms", g.vRaw / g.vN, g.vOut / g.vN); g.vRaw = g.vOut = 0; g.vN = 0;
}

// ---------------------------------------------------------------- ganchos na IAT
static BOOL WINAPI hkPeek(LPMSG m, HWND w, UINT a, UINT b, UINT r) {
    static bool fresh = false; if (fresh && !w && !a && !b && (r & PM_REMOVE) && g_gameTid == GetCurrentThreadId()) { fresh = false; DWORD e = GetLastError(); mouseBegin(); preStart(); SetLastError(e); }
    BOOL res = g_realPeek(m, w, a, b, r);
    if (res) g_msgs.fetch_add(1, std::memory_order_relaxed);
    // O motor esvazia a fila uma vez por quadro: a chamada que volta vazia marca o quadro.
    if (!res && !w && !a && !b && (r & PM_REMOVE)) {
        static DWORD tid = GetCurrentThreadId();
        if (tid == GetCurrentThreadId()) { DWORD e = GetLastError(); uint32_t n = g_pre.n + 1; g_pre.tick[n & 63] = nowMs(); double pv = g_pre.tick[(n - 1) & 63]; g_pre.n = n; onFrame(); stepSmooth(g_pre.tick[n & 63] - pv); fresh = true; SetLastError(e); }
    }
    return res;
}
// O Unreal termina com TerminateProcess(ele mesmo, 0) ao sair e com 3 depois de um erro: o DllMain nao e avisado em nenhum dos dois.
static BOOL(WINAPI* g_realTerm)(HANDLE, UINT);
static BOOL WINAPI hkTerm(HANDLE h, UINT code) {
    if (!code && (h == GetCurrentProcess() || GetProcessId(h) == GetCurrentProcessId())) {
        logf("fim: saida normal"); flushLog();
        if (!g_guard.empty() && optn("crashguard", "enable", 1)) guardWrite(0);
    }
    return g_realTerm(h, code);
}
// Diagnostico de leitura: em jogo, guarda quando cada bloco de 64 KB foi lido pela ultima vez, para saber quanto e releitura e de que parte de qual arquivo.
static struct { bool on; uint64_t* key; float* at; uint64_t total, rep[4]; struct { uint64_t k; uint64_t b; HANDLE h; } reg[4096]; SRWLOCK lock = SRWLOCK_INIT; } g_rd;
static const size_t RDN = 1u << 20;
static void readInit() {
    g_rd.key = (uint64_t*)VirtualAlloc(nullptr, RDN * 8, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); g_rd.at = (float*)VirtualAlloc(nullptr, RDN * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); g_rd.on = g_rd.key && g_rd.at;
}
static void readNote(HANDLE h, uint64_t off, DWORD n) {
    float t = (float)nowSec(); AcquireSRWLockExclusive(&g_rd.lock); g_rd.total += n;
    for (uint64_t b = off >> 16, e = (off + n - 1) >> 16; b <= e; b++) {
        uint64_t k = (((uint64_t)(uintptr_t)h & 0xFFFFFF) << 40) ^ b ^ 1ull << 63, i = (k * 0x9E3779B97F4A7C15ull) >> 44; int c = 0;
        while (c < 8 && g_rd.key[i] && g_rd.key[i] != k) { i = (i + 1) & (RDN - 1); c++; }
        if (g_rd.key[i] == k) {
            float d = t - g_rd.at[i]; g_rd.rep[d < 1 ? 0 : d < 10 ? 1 : d < 60 ? 2 : 3] += 65536;
            uint64_t rk = (((uint64_t)(uintptr_t)h & 0xFFFFFF) << 40 | b >> 6) + 1; size_t j = (rk * 0x9E3779B97F4A7C15ull) >> 52; int q = 0;
            while (q < 16 && g_rd.reg[j].k && g_rd.reg[j].k != rk) { j = (j + 1) & 4095; q++; }
            if (q < 16) { g_rd.reg[j].k = rk; g_rd.reg[j].b += 65536; g_rd.reg[j].h = h; }
        }
        g_rd.key[i] = k; g_rd.at[i] = t;
    }
    ReleaseSRWLockExclusive(&g_rd.lock);
}
static void readSummary() {
    if (!g_rd.on || !g_rd.total) return; AcquireSRWLockExclusive(&g_rd.lock); uint64_t tot = g_rd.total, rep[4]; memcpy(rep, g_rd.rep, sizeof rep); static decltype(g_rd.reg) reg; memcpy(reg, g_rd.reg, sizeof reg);
    g_rd.total = 0; memset(g_rd.rep, 0, sizeof rep); memset(g_rd.reg, 0, sizeof reg); ReleaseSRWLockExclusive(&g_rd.lock);
    logf("releitura: de %llu MB em jogo, %llu MB ja tinham sido lidos (ha menos de 1 s: %llu, 10 s: %llu, 60 s: %llu, mais: %llu)", (unsigned long long)(tot >> 20), (unsigned long long)((rep[0] + rep[1] + rep[2] + rep[3]) >> 20), (unsigned long long)(rep[0] >> 20), (unsigned long long)(rep[1] >> 20), (unsigned long long)(rep[2] >> 20), (unsigned long long)(rep[3] >> 20));
    for (int n = 0; n < 12; n++) {
        int m = 0; for (int i = 1; i < 4096; i++) if (reg[i].b > reg[m].b) m = i; if (reg[m].b < 8 << 20) break;
        wchar_t w[MAX_PATH] = L"?"; DWORD c = GetFinalPathNameByHandleW(reg[m].h, w, MAX_PATH, 0); std::string nm; if (c && c < MAX_PATH) for (wchar_t* q = w; *q; q++) nm += (char)*q; size_t sl = nm.rfind('\\'); if (sl != std::string::npos) nm = nm.substr(sl + 1);
        logf("releitura: %s em %llu MB: %llu MB relidos", nm.c_str(), (unsigned long long)(((reg[m].k - 1) & 0xFFFFFFFFFFull) << 2), (unsigned long long)(reg[m].b >> 20)); reg[m].b = 0;
    }
}
static BOOL WINAPI hkRead(HANDLE h, LPVOID p, DWORD n, LPDWORD r, LPOVERLAPPED o) {
    if (g_rd.on && n && (g_gameplay || TBENCH)) { DWORD e = GetLastError(); LARGE_INTEGER z{}, c{}; if (o) { c.LowPart = o->Offset; c.HighPart = o->OffsetHigh; } else SetFilePointerEx(h, z, &c, FILE_CURRENT); readNote(h, c.QuadPart, n); SetLastError(e); }
    g_readBytes.fetch_add(n, std::memory_order_relaxed); return g_realReadFile(h, p, n, r, o); }

// Devolver blocos grandes ao Windows custa ms (desmapear paginas). MEM_RELEASE pode esperar: o endereco segue reservado ate la.
static SRWLOCK g_freeLock = SRWLOCK_INIT; static CONDITION_VARIABLE g_freeCv = CONDITION_VARIABLE_INIT;
struct Blk { void* p; size_t n; }; static Blk g_q[1024]; static unsigned g_qh, g_qn; static size_t g_qBytes; static size_t g_freeMin, g_freeMax;
static BOOL WINAPI hkFree(LPVOID p, SIZE_T n, DWORD type) {
    if (type == MEM_RELEASE && !n && p) {
        MEMORY_BASIC_INFORMATION i;
        if (VirtualQuery(p, &i, sizeof i) && i.AllocationBase == p && i.State == MEM_COMMIT && i.Type == MEM_PRIVATE && i.RegionSize >= g_freeMin) {
            bool ok = false; AcquireSRWLockExclusive(&g_freeLock);
            if (g_qn < 1024 && g_qBytes + i.RegionSize <= g_freeMax) { g_q[(g_qh + g_qn++) % 1024] = {p, i.RegionSize}; g_qBytes += i.RegionSize; ok = true; }
            ReleaseSRWLockExclusive(&g_freeLock);
            if (ok) { WakeConditionVariable(&g_freeCv); return TRUE; }
        }
    }
    return g_realVirtualFree(p, n, type);
}
static DWORD WINAPI freeThread(void*) {
    for (;;) {
        AcquireSRWLockExclusive(&g_freeLock);
        while (!g_qn) SleepConditionVariableSRW(&g_freeCv, &g_freeLock, INFINITE, 0);
        Blk b = g_q[g_qh]; g_qh = (g_qh + 1) % 1024; g_qn--; ReleaseSRWLockExclusive(&g_freeLock);
        g_realVirtualFree(b.p, 0, MEM_RELEASE); g_asyncFrees++; g_asyncFreeBytes += b.n;
        AcquireSRWLockExclusive(&g_freeLock); g_qBytes -= b.n; ReleaseSRWLockExclusive(&g_freeLock);
    }
}
template <class F> static bool iat(const char* dll, const char* fn, F hook, F* real) {
    auto b = (uint8_t*)g_exe; auto nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; if (!d.VirtualAddress) return false;
    for (auto i = (IMAGE_IMPORT_DESCRIPTOR*)(b + d.VirtualAddress); i->Name; i++) {
        if (_stricmp((char*)b + i->Name, dll) || !i->OriginalFirstThunk) continue;
        auto o = (IMAGE_THUNK_DATA*)(b + i->OriginalFirstThunk), t = (IMAGE_THUNK_DATA*)(b + i->FirstThunk);
        for (; o->u1.AddressOfData; o++, t++) {
            if (IMAGE_SNAP_BY_ORDINAL(o->u1.Ordinal) || strcmp(((IMAGE_IMPORT_BY_NAME*)(b + o->u1.AddressOfData))->Name, fn)) continue;
            DWORD old; if (!VirtualProtect(&t->u1.Function, 8, PAGE_READWRITE, &old)) return false;
            *real = (F)t->u1.Function; InterlockedExchange64((LONG64*)&t->u1.Function, (LONG64)hook);
            VirtualProtect(&t->u1.Function, 8, old, &old); return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- FMOD Studio
// Ao iniciar uma cena, o jogo chama EventInstance::start e logo depois System::flushCommands, que segura a thread do jogo
// ate a thread de audio completar dois ciclos (~20 ms cada). Sem a espera, o proprio System::update do quadro envia o start.
// Enquanto isso o FMOD ja responde STARTING (conferido com a fmodstudio.dll e os bancos do jogo): a cena nao parece encerrada.
typedef int (*FmodFn)(void*);
static FmodFn g_fmStart, g_fmFlush;
static struct { void* inst; uint8_t* ret; } g_fmLast;                 // so a thread do jogo mexe
static int hkFmStart(void* inst) {
    int r = g_fmStart(inst);
    if (GetCurrentThreadId() == g_gameTid) g_fmLast = {r == 0 ? inst : nullptr, (uint8_t*)__builtin_return_address(0)};
    return r;
}
static int hkFmFlush(void* sys) {
    auto ret = (uint8_t*)__builtin_return_address(0);
    if (GetCurrentThreadId() == g_gameTid) {
        void* inst = g_fmLast.inst; g_fmLast.inst = nullptr;
        if (inst && ret > g_fmLast.ret && ret - g_fmLast.ret < 0x60) {   // start seguido de flush na mesma funcao: o caso das cenas
            logf("fmod: cena iniciada sem esperar a thread de audio"); return 0;
        }
    }
    double t = nowSec(); int r = g_fmFlush(sys); t = (nowSec() - t) * 1000;
    static std::atomic<int> left{100}; if (t > 3 && left-- > 0) logf("fmod: espera de %.1f ms em exe+%llx", t, (unsigned long long)(ret - (uint8_t*)g_exe));
    return r;
}
// Importacao com carga adiada: o ponteiro real so entra na tabela no primeiro uso, entao o original vem direto da DLL.
template <class F> static bool delayIat(const char* dll, const char* fn, F hook, F* real) {
    HMODULE m = GetModuleHandleA(dll); F f = m ? (F)(void*)GetProcAddress(m, fn) : nullptr; if (!f) return false;
    auto b = (uint8_t*)g_exe; auto nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT]; if (!d.VirtualAddress) return false;
    for (auto i = (DWORD*)(b + d.VirtualAddress); i[1]; i += 8) {      // atributos, nome, modulo, IAT, INT, ...
        if (!(i[0] & 1) || _stricmp((char*)b + i[1], dll)) continue;
        auto t = (IMAGE_THUNK_DATA*)(b + i[3]), o = (IMAGE_THUNK_DATA*)(b + i[4]);
        for (; o->u1.AddressOfData; o++, t++) {
            if (IMAGE_SNAP_BY_ORDINAL(o->u1.Ordinal) || strcmp(((IMAGE_IMPORT_BY_NAME*)(b + o->u1.AddressOfData))->Name, fn)) continue;
            DWORD old; if (!VirtualProtect(&t->u1.Function, 8, PAGE_READWRITE, &old)) return false;
            *real = f; InterlockedExchange64((LONG64*)&t->u1.Function, (LONG64)hook);
            VirtualProtect(&t->u1.Function, 8, old, &old); return true;
        }
    }
    return false;
}
static void hookFmod() {
    if (g_fmStart || g_safe || !optn("cutsceneaudio", "nowait", 1)) return;
    bool ok = delayIat("fmodstudio.dll", "?flushCommands@System@Studio@FMOD@@QEAA?AW4FMOD_RESULT@@XZ", &hkFmFlush, &g_fmFlush)
           && delayIat("fmodstudio.dll", "?start@EventInstance@Studio@FMOD@@QEAA?AW4FMOD_RESULT@@XZ", &hkFmStart, &g_fmStart);
    logf(ok ? "fmod: inicio de cena sem espera ligado" : "fmod: funcoes nao achadas, inicio de cena fica como no jogo");
}

// ---------------------------------------------------------------- threads do motor
enum { T_GAME, T_RENDER, T_RHI, T_SUBMIT, T_FG0, T_FG1, T_COUNT };
static const char* const kTName[T_COUNT] = {"GameThread", "RenderThread", "RHIThread", "RHISubmissionThread", "Foreground Worker #0", "Foreground Worker #1"};
struct Watched { HANDLE h; DWORD tid; uint8_t* stackBase; };
static const int W_MAX = 24; static Watched g_w[W_MAX]; static std::atomic<int> g_wX{T_COUNT}; /* depois de T_COUNT: Background Workers */ static std::atomic<int> g_wReady[T_COUNT];
struct Named { HANDLE h; char g[24]; }; static Named g_all[512]; static std::atomic<int> g_allN{0};   // CPU por grupo de threads
static HANDLE g_pool[64]; static std::atomic<int> g_poolN{0};
static int g_poolState = -1; static DWORD_PTR g_poolMask, g_allMask;

static uint8_t* stackBaseOf(HANDLE h) {
    typedef LONG(NTAPI * F)(HANDLE, int, PVOID, ULONG, PULONG);
    static F f = (F)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    struct { LONG st; void* teb; void* id[2]; ULONG_PTR aff; LONG a, b; } i{};
    return f && f(h, 0, &i, sizeof i, nullptr) >= 0 && i.teb ? (uint8_t*)((NT_TIB*)i.teb)->StackBase : nullptr;
}
static void scanThreads(bool raise) {
    static auto getDesc = (HRESULT(WINAPI*)(HANDLE, PWSTR*))(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription");
    static std::map<DWORD, bool> done, listed;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); if (s == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 e{sizeof e}; DWORD pid = GetCurrentProcessId();
    for (BOOL ok = Thread32First(s, &e); ok; ok = Thread32Next(s, &e)) {
        if (e.th32OwnerProcessID != pid || done.count(e.th32ThreadID)) continue;
        HANDLE h = OpenThread(THREAD_QUERY_INFORMATION | THREAD_SET_INFORMATION | THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, e.th32ThreadID); if (!h) continue;
        PWSTR d = nullptr; std::string nm; if (getDesc && SUCCEEDED(getDesc(h, &d)) && d) { for (PWSTR c = d; *c; c++) nm += (char)*c; LocalFree(d); }
        if (e.th32ThreadID == g_gameTid) nm = "GameThread";
        if (int n = g_allN; !nm.empty() && n < 512 && !listed.count(e.th32ThreadID)) {
            Named& a = g_all[n]; std::string g = nm.substr(0, sizeof a.g - 1); while (g.size() > 1 && strchr("0123456789 #_-", g.back())) g.pop_back();
            strcpy(a.g, g.c_str()); if (DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &a.h, 0, FALSE, DUPLICATE_SAME_ACCESS)) { g_allN = n + 1; listed[e.th32ThreadID] = true; }
        }
        bool kept = false;
        if (int x = g_wX; !nm.compare(0, 17, "Background Worker") && x < W_MAX) { g_w[x] = {h, e.th32ThreadID, stackBaseOf(h)}; if (g_w[x].stackBase) { g_wX = x + 1; kept = done[e.th32ThreadID] = true; } }
        if (!nm.compare(0, 17, "PSOPrecompilePool") || !nm.compare(0, 14, "D3D Background")) { int n = g_poolN; if (n < 64) { g_pool[n] = h; g_poolN = n + 1; g_poolState = -1; kept = done[e.th32ThreadID] = true; } }
        for (int i = 0; i < T_COUNT && !kept; i++) if (!nm.compare(0, strlen(kTName[i]), kTName[i]) && !g_wReady[i]) {
            g_w[i] = {h, e.th32ThreadID, stackBaseOf(h)}; g_wReady[i] = g_w[i].stackBase ? 1 : 0; kept = done[e.th32ThreadID] = true;
            if (raise && GetThreadPriority(h) < THREAD_PRIORITY_ABOVE_NORMAL && SetThreadPriority(h, THREAD_PRIORITY_ABOVE_NORMAL)) logf("threads: %s (%lu) acima do normal", nm.c_str(), e.th32ThreadID);
        }
        if (!kept && !nm.compare(0, 19, "Foreground Worker #") && !done[e.th32ThreadID]) {      // as que passam das duas acompanhadas
            done[e.th32ThreadID] = true;
            if (raise && GetThreadPriority(h) < THREAD_PRIORITY_ABOVE_NORMAL && SetThreadPriority(h, THREAD_PRIORITY_ABOVE_NORMAL)) logf("threads: %s (%lu) acima do normal", nm.c_str(), e.th32ThreadID);
        }
        if (!kept) CloseHandle(h);
    }
    CloseHandle(s);
}
// O motor usa 75% dos nucleos para compilar PSOs. Cada um leva ~300 ms, e ao entrar numa area chegam varios juntos:
// o quadro disputa CPU com eles. Em jogo ficam so em parte dos nucleos; no menu e no carregamento, em todos.
static void poolCpus(int n) {
    DWORD_PTR sys; if (!GetProcessAffinityMask(GetCurrentProcess(), &g_allMask, &sys)) return;
    int c = __builtin_popcountll(g_allMask); if (n <= 0) { if (c < 6) return; n = c * 3 / 8; }
    if (n >= c) return;
    g_poolMask = 0; for (int i = 63; i >= 0 && n; i--) if (g_allMask >> i & 1) { g_poolMask |= (DWORD_PTR)1 << i; n--; }
}
static void poolUpdate() {
    int want = g_gameplay ? 1 : 0, n = g_poolN; if (!g_poolMask || !n || want == g_poolState) return;
    int ok = 0; for (int i = 0; i < n; i++) ok += SetThreadAffinityMask(g_pool[i], want ? g_poolMask : g_allMask) != 0;
    g_poolState = want; logf("pso: %d de %d threads de compilacao e do Direct3D em %d nucleos (%s)", ok, n, __builtin_popcountll(want ? g_poolMask : g_allMask), want ? "em jogo" : "menu/carregamento");
}

// ---------------------------------------------------------------- pilhas durante a travada
// Uma thread so olha o relogio. Quando o quadro passa do limite, copia a pilha de cada thread do motor (parada por
// microssegundos, sem alocar nem pegar trava) e desmonta a COPIA depois de soltar a thread.
static const size_t STK = 96 * 1024, PAD = 64 * 1024;
static uint8_t* g_copy; static double g_profMs; static int g_profLeft; static std::wstring g_hitFile;
struct Smp { uint8_t th, n; void* f[40]; }; static Smp* g_smp; static const int MAXS = 1200;
// Um endereco de retorno aponta para o codigo do exe logo depois de um call. So le a copia da pilha e o codigo: nada e desmontado nem executado.
static bool afterCall(DWORD64 r) {
    if (!inText((void*)(r - 8)) || !inText((void*)r)) return false; auto p = (const uint8_t*)r;
    if (p[-5] == 0xE8) return true;
    return (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) || (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) || (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10) || (p[-7] == 0xFF && (p[-6] & 0x38) == 0x10);
}
static bool sampleOne(int th, Smp& o) {
    Watched& w = g_w[th]; alignas(16) CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if (SuspendThread(w.h) == (DWORD)-1) return false;
    size_t n = 0; uint8_t* lo = nullptr;
    if (GetThreadContext(w.h, &c)) { lo = (uint8_t*)c.Rsp; if (lo < w.stackBase && w.stackBase - lo < (8 << 20)) { n = std::min<size_t>(w.stackBase - lo, STK); SIZE_T got = 0; ReadProcessMemory(GetCurrentProcess(), lo, g_copy, n, &got); n = got; } }   // se a pilha acabar antes do esperado, a copia para em vez de derrubar o jogo
    ResumeThread(w.h);
    if (!n) return false;
    o.th = (uint8_t)th; o.n = 0; o.f[o.n++] = (void*)c.Rip;
    for (size_t i = 0; i + 8 <= n && o.n < 40; i += 8) { DWORD64 v = *(DWORD64*)(g_copy + i); if (afterCall(v)) o.f[o.n++] = (void*)v; }
    return o.n > 0;
}
static std::string addr(void* p) {
    HMODULE m; char b[MAX_PATH + 32];
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)p, &m)) return "?";
    if (m == g_exe) { snprintf(b, sizeof b, "exe+%llx", (unsigned long long)((uint8_t*)p - (uint8_t*)m)); return b; }
    char n[MAX_PATH]; GetModuleFileNameA(m, n, MAX_PATH); const char* q = strrchr(n, '\\'); snprintf(b, sizeof b, "%s+%llx", q ? q + 1 : n, (unsigned long long)((uint8_t*)p - (uint8_t*)m)); return b;
}
static void startHelper() {      // traduz os enderecos com o .pdb do proprio jogo, so depois que o jogo fecha
    wchar_t self[MAX_PATH], sys[MAX_PATH]; GetModuleFileNameW(g_self, self, MAX_PATH); GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = std::wstring(L"\"") + sys + L"\\rundll32.exe\" \"" + self + L"\",Symbolize " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, BELOW_NORMAL_PRIORITY_CLASS | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
}
static void report(int ns, double ms, double cores, double poolCores, const std::string& who) {
    std::string out; char b[256]; snprintf(b, sizeof b, "\r\n=== %.2fs  quadro de %.1f ms  %.1f nucleos ocupados, %.1f compilando PSO%s\r\n", nowSec(), ms, cores, poolCores, g_gameplay ? "" : "  (menu/carregamento)"); out = b; out += "cpu:" + who + "\r\n";
    for (int th = 0; th <= T_COUNT; th++) {
        std::map<std::vector<void*>, int> g; int tot = 0;
        for (int i = 0; i < ns; i++) if (std::min<int>(g_smp[i].th, T_COUNT) == th) { g[std::vector<void*>(g_smp[i].f, g_smp[i].f + g_smp[i].n)]++; tot++; }
        if (!tot) continue;
        std::vector<std::pair<int, const std::vector<void*>*>> v; for (auto& k : g) v.push_back({k.second, &k.first});
        std::sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.first > y.first; });
        snprintf(b, sizeof b, "-- %s: %d amostras\r\n", th < T_COUNT ? kTName[th] : "Background Workers", tot); out += b;
        for (size_t k = 0; k < v.size() && k < 5; k++) { snprintf(b, sizeof b, "  [%d]", v[k].first); out += b; for (void* p : *v[k].second) out += " " + addr(p); out += "\r\n"; }
    }
    HANDLE h = CreateFileW(g_hitFile.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr); DWORD w;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(h); }
}
static uint64_t poolCycles() { uint64_t s = 0; for (int i = 0, n = g_poolN; i < n; i++) { ULONG64 c = 0; QueryThreadCycleTime(g_pool[i], &c); s += c; } return s; }
static void allCycles(std::vector<ULONG64>& c) { c.assign(g_allN, 0); for (size_t i = 0; i < c.size(); i++) QueryThreadCycleTime(g_all[i].h, &c[i]); }
static std::string topGroups(const std::vector<ULONG64>& a, const std::vector<ULONG64>& b, double dt) {
    std::map<std::string, double> g; for (size_t i = 0; i < a.size() && i < b.size(); i++) g[g_all[i].g] += double(b[i] - a[i]) / dt;
    std::vector<std::pair<double, std::string>> v; for (auto& k : g) if (k.second >= 0.05) v.push_back({k.second, k.first});
    std::sort(v.rbegin(), v.rend()); std::string s; char t[64];
    for (size_t i = 0; i < v.size() && i < 12; i++) { snprintf(t, sizeof t, " %s=%.2f", v[i].second.c_str(), v[i].first); s += t; }
    return s;
}
// Amostras curtas (3 s a cada 15 s de jogo) contadas por posicao no ciclo de 5 quadros. O que aparece bem mais numa posicao e o que pesa nela.
static int g_phLeft; static std::wstring g_phFile;
static void phaseBurst() {
    typedef std::map<void*, std::vector<int>> Cnt; static Cnt c[5]; static int tot[5][5];      // jogo, render, RHI, foreground, background
    static const char* const gn[5] = {"GameThread", "RenderThread", "RHIThread", "Foreground Workers", "Background Workers"};
    double t0 = nowSec(); uint32_t first = g_frameNo;
    while (nowSec() - t0 < 3 && g_gameplay) {
        for (int i = 0, n = g_wX; i < n; i++) {
            if (i == T_SUBMIT || (i < T_COUNT && !g_wReady[i])) continue;
            int ph = g_frameNo % 5, g = i >= T_COUNT ? 4 : i >= T_FG0 ? 3 : i; Smp& o = g_smp[0]; if (!sampleOne(i, o)) continue;
            tot[g][ph]++; std::sort(o.f, o.f + o.n); int k = int(std::unique(o.f, o.f + o.n) - o.f);
            for (int j = 0; j < k; j++) { auto& v = c[g][o.f[j]]; if (v.empty()) v.resize(5); v[ph]++; }
        }
        Sleep(1);
    }
    std::string out; char b[200]; snprintf(b, sizeof b, "quadros %u a %u, contagem por (numero do quadro %% 5)\r\n", first, (unsigned)g_frameNo); out = b;
    for (int g = 0; g < 5; g++) {
        snprintf(b, sizeof b, "## %s %d %d %d %d %d\r\n", gn[g], tot[g][0], tot[g][1], tot[g][2], tot[g][3], tot[g][4]); out += b;
        for (auto& k : c[g]) { auto& v = k.second; if (v[0] + v[1] + v[2] + v[3] + v[4] < 8) continue; snprintf(b, sizeof b, "%d %d %d %d %d ", v[0], v[1], v[2], v[3], v[4]); out += b + addr(k.first) + "\r\n"; }
    }
    writeAll(g_phFile, out); g_phLeft--;
}
static DWORD WINAPI profiler(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); bool helper = false; std::vector<ULONG64> a0, a1;
    double nextPh = 0;
    while (g_profLeft > 0 || g_phLeft > 0) {
        if (g_phLeft > 0) { double t = nowSec(); if (!g_gameplay) nextPh = t + 8; else if (nextPh && t > nextPh) { phaseBurst(); nextPh = nowSec() + 12; if (!helper) { helper = true; startHelper(); } } }
        Sleep(1); if (g_profLeft <= 0 || !g_gameplay) continue; double f = g_lastPres, T = g_presT;
        if (!f || T < 3 || T > 25 || nowMs() - f < T + g_profMs) continue;         // a entrega ja esta atrasada
        ULONG64 c0 = 0, c1 = 0; QueryProcessCycleTime(GetCurrentProcess(), &c0); uint64_t p0 = poolCycles(), t0 = __rdtsc(); int ns = 0; allCycles(a0);
        while (g_lastPres == f && nowMs() - f < 400) { int e = g_wX; if (ns + e <= MAXS) for (int i = 0; i < e; i++) if ((i >= T_COUNT || g_wReady[i]) && sampleOne(i, g_smp[ns])) ns++; Sleep(1); }
        double dt = double(__rdtsc() - t0); QueryProcessCycleTime(GetCurrentProcess(), &c1); allCycles(a1); if (!ns || dt <= 0 || g_lastPres == f) continue;
        report(ns, (double)g_lastPres - f, (c1 - c0) / dt, (poolCycles() - p0) / dt, topGroups(a0, a1, dt)); g_profLeft--;
        if (!helper) { helper = true; startHelper(); }
    }
    return 0;
}
// Le os simbolos publicos direto do .pdb (formato MSF 7): o do jogo tem 2 GB e o dbghelp nao devolveu nome nenhum.
struct Pdb {
    HANDLE f = INVALID_HANDLE_VALUE; uint32_t bs = 0; std::vector<uint32_t> dir; std::string err;
    std::vector<char> rec; std::vector<std::pair<uint32_t, uint32_t>> pub;   // rva, posicao em rec
    ~Pdb() { if (f != INVALID_HANDLE_VALUE) CloseHandle(f); }
    bool at(uint64_t off, void* p, uint32_t n) { LARGE_INTEGER o; o.QuadPart = off; DWORD r = 0; return SetFilePointerEx(f, o, nullptr, FILE_BEGIN) && ::ReadFile(f, p, n, &r, nullptr) && r == n; }
    bool blocks(const uint32_t* b, uint64_t size, std::vector<char>& out) {
        out.resize(size);
        for (uint64_t i = 0, n = (size + bs - 1) / bs; i < n;) {              // junta blocos vizinhos numa leitura so
            uint64_t k = 1; while (i + k < n && b[i + k] == b[i] + k && (k + 1) * bs <= (64u << 20)) k++;
            if (!at((uint64_t)b[i] * bs, &out[i * bs], (uint32_t)std::min<uint64_t>(k * bs, size - i * bs))) return false;
            i += k;
        }
        return true;
    }
    bool stream(uint32_t s, std::vector<char>& out) {
        if (dir.empty() || s >= dir[0]) return false;
        size_t p = 1 + dir[0]; for (uint32_t i = 0; i < s; i++) if (dir[1 + i] != 0xFFFFFFFF) p += ((uint64_t)dir[1 + i] + bs - 1) / bs;
        uint32_t size = dir[1 + s]; return size != 0xFFFFFFFF && size && p + ((uint64_t)size + bs - 1) / bs <= dir.size() && blocks(&dir[p], size, out);
    }
    bool open(const std::wstring& exe, const std::wstring& path) {
        uint32_t sb[14]; f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f == INVALID_HANDLE_VALUE) { err = "pdb nao encontrado"; return false; }
        if (!at(0, sb, sizeof sb) || memcmp(sb, "Microsoft C/C++ MSF 7.00", 24)) { err = "pdb em outro formato"; return false; }
        bs = sb[8]; uint32_t dirBytes = sb[11]; if (bs < 512 || bs > 65536 || dirBytes < 8) { err = "cabecalho do pdb invalido"; return false; }
        uint32_t nb = (uint32_t)(((uint64_t)dirBytes + bs - 1) / bs), nm = (uint32_t)(((uint64_t)nb * 4 + bs - 1) / bs);
        std::vector<uint32_t> mapOf(nm); std::vector<char> m, d, dbi, hdr(4096);
        if (nm > (bs - 52) / 4 || !at(52, mapOf.data(), nm * 4) || !blocks(mapOf.data(), (uint64_t)nb * 4, m) || !blocks((uint32_t*)m.data(), dirBytes, d)) { err = "indice do pdb ilegivel"; return false; }
        dir.assign((uint32_t*)d.data(), (uint32_t*)d.data() + dirBytes / 4);
        if (!stream(3, dbi) || dbi.size() < 64) { err = "tabela de modulos ilegivel"; return false; }
        uint16_t sym; memcpy(&sym, &dbi[20], 2); if (!stream(sym, rec)) { err = "simbolos ilegiveis"; return false; }
        HANDLE e = CreateFileW(exe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); DWORD r = 0;
        bool ok = e != INVALID_HANDLE_VALUE && ::ReadFile(e, hdr.data(), 4096, &r, nullptr) && r == 4096; if (e != INVALID_HANDLE_VALUE) CloseHandle(e);
        if (!ok) { err = "exe ilegivel"; return false; }
        auto nt = (IMAGE_NT_HEADERS*)(&hdr[0] + ((IMAGE_DOS_HEADER*)&hdr[0])->e_lfanew); auto sec = IMAGE_FIRST_SECTION(nt); int ns = nt->FileHeader.NumberOfSections;
        for (size_t p = 0; p + 14 < rec.size();) {
            uint16_t len, kind, seg; uint32_t off; memcpy(&len, &rec[p], 2); memcpy(&kind, &rec[p + 2], 2); if (len < 2 || p + 2 + len > rec.size()) break;
            if (kind == 0x110E && len >= 13) { memcpy(&off, &rec[p + 8], 4); memcpy(&seg, &rec[p + 12], 2); if (seg >= 1 && seg <= ns) pub.push_back({sec[seg - 1].VirtualAddress + off, (uint32_t)p + 14}); }
            p += 2 + len;
        }
        std::sort(pub.begin(), pub.end()); if (pub.empty()) err = "pdb sem simbolos publicos"; return !pub.empty();
    }
    std::string name(uint32_t rva) {
        auto i = std::upper_bound(pub.begin(), pub.end(), std::make_pair(rva, 0xFFFFFFFFu)); if (i == pub.begin()) return "?";
        --i; std::string n(&rec[i->second], strnlen(&rec[i->second], std::min<size_t>(160, rec.size() - i->second))); char x[24]; snprintf(x, sizeof x, "+%x", rva - i->first); return n + x;
    }
};
extern "C" void CALLBACK SymbolizeW(HWND, HINSTANCE, LPWSTR arg, int) {
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, _wtoi(arg)); if (p) { WaitForSingleObject(p, INFINITE); CloseHandle(p); }
    wchar_t self[MAX_PATH]; GetModuleFileNameW(g_self, self, MAX_PATH); std::wstring dir = self; dir.resize(dir.find_last_of(L'\\') + 1);
   
    std::string out; std::wstring base = dir + L"Townfall-Win64-Shipping"; Pdb pdb; bool ok = pdb.open(base + L".exe", base + L".pdb");
    out = ok ? "(simbolos: " + std::to_string(pdb.pub.size()) + ")\r\n" : "(sem nomes: " + pdb.err + ")\r\n";
    std::map<uint32_t, std::string> memo; const std::string head = out;
    for (const wchar_t* fn : {L"TownfallStutterFix.hitches", L"TownfallStutterFix.phase"}) {
    std::string in; if (!readAll(dir + fn + L".txt", in)) continue;
    bool list = !wcscmp(fn, L"TownfallStutterFix.phase"); size_t i = 0; out = head;
    while (i < in.size()) {
        if (ok && !in.compare(i, 4, "exe+")) {
            char* e; uint32_t rva = strtoul(&in[i + 4], &e, 16); auto it = memo.find(rva); if (it == memo.end()) it = memo.emplace(rva, pdb.name(rva)).first;
            out += (list ? "" : "\r\n        ") + in.substr(i, e - &in[i]) + " " + it->second; i = e - &in[0];
        } else out += in[i++];
    }
    writeAll(dir + fn + L".sym.txt", out);
    }
}

// ---------------------------------------------------------------- registro por quadro
// 48 bytes por quadro, guardados na memoria e gravados pela thread de servico: mostra qual thread pesa em cada quadro.
struct Rec { float t, ms, th[T_COUNT], total, pso; uint32_t msgs; uint32_t kb; };   // t em s; ms de CPU por thread
static_assert(sizeof(Rec) == 48, "formato lido pela analise");
static std::vector<Rec> g_rec; static SRWLOCK g_recLock = SRWLOCK_INIT; static HANDLE g_recFile = INVALID_HANDLE_VALUE; static size_t g_recMax;
static void recordFrame(double ms, uint64_t bytes) {
    static ULONG64 last[T_COUNT + 2]; static uint64_t tsc; uint32_t msgs = g_msgs.exchange(0); if (g_recFile == INVALID_HANDLE_VALUE) return;
    ULONG64 c[T_COUNT + 2] = {}; for (int i = 0; i < T_COUNT; i++) if (g_wReady[i]) QueryThreadCycleTime(g_w[i].h, &c[i]);
    QueryProcessCycleTime(GetCurrentProcess(), &c[T_COUNT]); c[T_COUNT + 1] = poolCycles();
    uint64_t now = __rdtsc(); double k = now > tsc && tsc ? ms / double(now - tsc) : 0; tsc = now;
    Rec r{}; r.t = (float)nowSec(); r.ms = (float)ms; r.msgs = msgs; r.kb = (uint32_t)(bytes >> 10); float* out[T_COUNT + 2]; for (int i = 0; i < T_COUNT; i++) out[i] = &r.th[i]; out[T_COUNT] = &r.total; out[T_COUNT + 1] = &r.pso;
    for (int i = 0; i < T_COUNT + 2; i++) { *out[i] = last[i] && c[i] >= last[i] ? float(double(c[i] - last[i]) * k) : 0; last[i] = c[i]; }
    if (TryAcquireSRWLockExclusive(&g_recLock)) { if (g_rec.size() < 20000) g_rec.push_back(r); ReleaseSRWLockExclusive(&g_recLock); }
}
static void flushRec() {
    if (g_recFile == INVALID_HANDLE_VALUE) return;
    static std::vector<Rec> v; v.clear(); if (v.capacity() < 4096) v.reserve(4096); AcquireSRWLockExclusive(&g_recLock); v.swap(g_rec); ReleaseSRWLockExclusive(&g_recLock);
    DWORD w; size_t n = v.size() * sizeof(Rec); if (n && n <= g_recMax && WriteFile(g_recFile, v.data(), (DWORD)n, &w, nullptr)) g_recMax -= n;
}

// ---------------------------------------------------------------- thread de servico
static void flushPres() {
    if (g_presFile == INVALID_HANDLE_VALUE) return;
    static std::vector<Pres> v; v.clear(); if (v.capacity() < 4096) v.reserve(4096); AcquireSRWLockExclusive(&g_presLock); v.swap(g_pres); ReleaseSRWLockExclusive(&g_presLock);
    DWORD w; size_t n = v.size() * sizeof(Pres); if (n && n <= g_presMax && WriteFile(g_presFile, v.data(), (DWORD)n, &w, nullptr)) g_presMax -= n;
}
static DWORD WINAPI service(void*) {
    if (g_pace.maxMs > 0) paceInit();
    if (g_safe < 2 && optn("engine", "enable", 1)) g_consoleReady = findConsole();
    flushLog(); bool saved = false; bool thr = optn("threads", "enable", 1) && !g_safe;
    for (int i = 1;; i++) {
        Sleep(500); if (g_rdDue.exchange(false)) readSummary(); flushLog(); flushRec(); flushPres(); if (g_cvarReady.exchange(false)) writeAll(g_dir + L"TownfallStutterFix.cvars.txt", g_cvarDump);
        if (g_guardOk && !saved) { saved = true; if (optn("crashguard", "enable", 1)) guardWrite(0); }
        if (g_gameTid && !g_safe && i % (i < 400 ? 10 : 60) == 0) scanThreads(thr);
        poolUpdate(); if (i % 10 == 0 && g_pace.have) findRefresh();
    }
}

#ifndef TLOOP
#define TLOOP 20
#endif
#ifdef TFIX_TEST   // teste fora do jogo: simula quadros na thread principal do exe real, com o console de verdade
static decltype(&GetCommandLineW) g_realCmd;
static void testFmod() { stepSmooth(10); logf("TESTE passo: +0x%llx valor %.4f", g_step.dt ? (unsigned long long)((uint8_t*)g_step.dt - (uint8_t*)g_exe) : 0ull, g_step.dt ? *g_step.dt : -1.0);     // fmodstudio.dll e bancos de verdade, chamados pelos ponteiros do exe, sem placa de som
    HMODULE c = LoadLibraryA("fmod.dll"), m = LoadLibraryA("fmodstudio.dll"); if (!c || !m) { logf("TESTE fmod: DLL nao carregou (%lu)", GetLastError()); return; }
    auto g = [&](const char* n) { return (void*)GetProcAddress(m, n); };
    auto create = (int (*)(void**, unsigned))g("FMOD_Studio_System_Create"); auto core = (int (*)(void*, void**))g("FMOD_Studio_System_GetCoreSystem"); auto init = (int (*)(void*, int, unsigned, unsigned, void*))g("FMOD_Studio_System_Initialize");
    auto load = (int (*)(void*, const char*, unsigned, void**))g("FMOD_Studio_System_LoadBankFile"); auto update = (int (*)(void*))g("FMOD_Studio_System_Update"); auto count = (int (*)(void*, int*))g("FMOD_Studio_Bank_GetEventCount");
    auto list = (int (*)(void*, void**, int, int*))g("FMOD_Studio_Bank_GetEventList"); auto inst = (int (*)(void*, void**))g("FMOD_Studio_EventDescription_CreateInstance"); auto stop = (int (*)(void*, int))g("FMOD_Studio_EventInstance_Stop"); auto len = (int (*)(void*, int*))g("FMOD_Studio_EventDescription_GetLength");
    auto setOut = (int (*)(void*, int))(void*)GetProcAddress(c, "FMOD_System_SetOutput");
    void *sys = nullptr, *cs = nullptr, *bk = nullptr; int e = -1; for (unsigned v = 0x20300; v >= 0x20200 && e; v--) e = create(&sys, v);
    core(sys, &cs); setOut(cs, 2); int e2 = init(sys, 256, 0, 0, nullptr); int e3 = -1;
    for (const char* n : {"Master.bank", "Master.strings.bank", "test.bank"}) { e3 = load(sys, n, 0, &bk); logf("TESTE fmod: %s %d", n, e3); }
    int n = 0; count(bk, &n); std::vector<void*> ev(n + 1); list(bk, ev.data(), n, &n); logf("TESTE fmod: criar %d iniciar %d, %d eventos", e, e2, n); if (!n) return;
    void* d = ev[0]; int best = 0; for (int i = 0; i < n; i++) { int l = 0; len(ev[i], &l); if (l > best) { best = l; d = ev[i]; } }
    { std::string z; for (int i = 0; i < n; i++) { void* x = nullptr; int c1 = inst(ev[i], &x); int l = 0; len(ev[i], &l); char b[48]; snprintf(b, sizeof b, " %d/%dms", c1, l); z += b; if (!c1) d = ev[i]; } logf("TESTE fmod: createInstance%s", z.c_str()); }
    auto fs = (FmodFn*)((uint8_t*)g_exe + 0x9c457b0), ff = (FmodFn*)((uint8_t*)g_exe + 0x9c45940); typedef int (*StateFn)(void*, int*);
    for (int pass = 0; pass < 2; pass++) {
        if (pass) hookFmod(); FmodFn S = pass ? *fs : (FmodFn)g("?start@EventInstance@Studio@FMOD@@QEAA?AW4FMOD_RESULT@@XZ"), F = pass ? *ff : (FmodFn)g("?flushCommands@System@Studio@FMOD@@QEAA?AW4FMOD_RESULT@@XZ");
        for (int k = 0; k < 4; k++) {
            void* in = nullptr; inst(d, &in); for (int i = 0; i < 10; i++) { update(sys); Sleep(8); }
            double t = nowSec(); int r = S(in); r |= F(sys); double dt = (nowSec() - t) * 1000; std::string seq; int prev = -1; double t1 = nowSec();
            auto G0 = (StateFn)g("?getPlaybackState@EventInstance@Studio@FMOD@@QEBA?AW4FMOD_RESULT@@PEAW4FMOD_STUDIO_PLAYBACK_STATE@@@Z");
            for (int i = 0; i < 60; i++) { int st = -1; G0(in, &st); if (st != prev) { prev = st; char b[48]; snprintf(b, sizeof b, " %.0fms:%d", (nowSec() - t1) * 1000, st); seq += b; } update(sys); Sleep(8); }
            logf("TESTE fmod %s: %.2f ms r=%d estados%s", pass ? "com gancho" : "original", dt, r, seq.c_str()); stop(in, 1);
        }
    }
}
static LPWSTR WINAPI hkCmd() {
    static bool done; LPWSTR r = g_realCmd();
    for (int i = 0; i < 200 && !g_consoleReady; i++) Sleep(10);
    if (done || !g_consoleReady || !consoleMgr()) return r;
    done = true; logf("TESTE: inicio"); auto sd = (HRESULT(WINAPI*)(HANDLE, PCWSTR))(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription");
    for (int i = 0; i < 6; i++) { HANDLE h = CreateThread(nullptr, 0, [](void*) -> DWORD { for (volatile int k = 0;; k = k + 1) if (!(k & 0xfffff)) Sleep(1); }, nullptr, 0, nullptr); sd(h, (L"PSOPrecompilePool " + std::to_wstring(i)).c_str()); } bool a = false, b = false, c = false; double t0 = nowSec();
    while (nowSec() - t0 < TLOOP) {
        double t = nowSec() - t0; onFrame(); DWORD d = 5;
        if (t > 8 && !a) { a = true; d = 40; setV(findVar("r.FilmGrain"), "1"); setV(findVar("gc.AllowParallelGC"), "0"); }
        { static bool z; if (!z && t > 14) { z = true; g_abStart = true; } }
        { static int k = 0; if (t > 9 + k * 0.5 && k < 3) { k++; if (!g_lim.v) g_lim.v = findVar("t.MaxFPS"); if (!g_lim.idx) g_lim.orig = getF(g_lim.v); g_lim.idx = (g_lim.idx + 1) % 3; setV(g_lim.v, std::to_string(g_lim.idx ? g_lim.fps[g_lim.idx - 1] : (int)g_lim.orig)); logf("TESTE limite %d -> %g", g_lim.idx, getF(g_lim.v)); } }
        if (t > 5) { static int z = 0; if (!z++) g_gameplay = true; dumpCvars(); }
        if (t > 12 && !b) { b = true; d = 600; }
        if (t > 22 && !c) { c = true; g_readBytes += 100 << 20; }
        Sleep(d);
        if (t > 22 && t < 25) { static float last = -1; float f = getF(findVar("t.MaxFPS")); if (f != last) logf("TESTE t.MaxFPS=%g", f); last = f; }
        if (t > 16) { static float last = -1; float f = getF(findVar("s.AsyncLoadingTimeLimit")); if (f != last) logf("TESTE AsyncLoadingTimeLimit=%g", f); last = f; }
    }
    testFmod(); logf("TESTE: fim"); flushLog();
#ifdef TEND
    (*(BOOL(WINAPI**)(HANDLE, UINT))((uint8_t*)g_exe + 0x7920528))(GetCurrentProcess(), TEND);
#endif
    return r;
}
#endif
// O motor escolhe sozinho quantas threads de frente cria e ignora o Engine.ini; so a linha de comando vale.
static decltype(&GetCommandLineW) g_realArgs; static std::wstring g_args; static int g_front;
static LPWSTR WINAPI hkArgs() {
    static LPWSTR r = [] { LPWSTR o = g_realArgs(); g_args = o ? o : L""; std::wstring l = g_args; for (auto& c : l) c = towlower(c);
        if (l.find(L"-foregroundworkers=") != std::wstring::npos) return o;
        g_args += L" -foregroundworkers=" + std::to_wstring(g_front); return (LPWSTR)g_args.c_str(); }();
    return r;
}
static void start() {
    QueryPerformanceFrequency(&g_freq); QueryPerformanceCounter(&g_t0);
    wchar_t p[MAX_PATH]; GetModuleFileNameW(g_self, p, MAX_PATH); g_dir = p; g_dir.resize(g_dir.find_last_of(L'\\') + 1);
    GetModuleFileNameW(nullptr, p, MAX_PATH); std::wstring exe = p; exe = exe.substr(exe.find_last_of(L'\\') + 1);
    if (_wcsicmp(exe.c_str(), L"Townfall-Win64-Shipping.exe")) return;    // outro programa: so repassa o som
    std::wstring lg = g_dir + L"TownfallStutterFix.log"; MoveFileExW(lg.c_str(), (g_dir + L"TownfallStutterFix.prev.log").c_str(), MOVEFILE_REPLACE_EXISTING);
    g_logFile = CreateFileW(lg.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    std::string txt; bool ini = readAll(g_dir + L"TownfallStutterFix.ini", txt); if (ini) loadIni(txt);
    detectHw(); SYSTEMTIME st; GetLocalTime(&st);
    logf("TownfallStutterFix " VERSION " - %04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    logf("pc: %lu threads, %llu MB de RAM, %llu MB de VRAM", g_cpus, (unsigned long long)g_ramMB, (unsigned long long)g_vramMB);
    auto has = [](const wchar_t* f) { return GetFileAttributesW((g_dir + f).c_str()) != INVALID_FILE_ATTRIBUTES ? "sim" : "nao"; };
    logf("outros mods: d3d12.dll (SCSKiller) %s, dwmapi.dll (UE4SS/Ultra+) %s, dxgi.dll (ReShade) %s", has(L"d3d12.dll"), has(L"dwmapi.dll"), has(L"dxgi.dll"));
    if (!ini) { logf("TownfallStutterFix.ini nao encontrado ao lado da DLL: nada foi aplicado"); }
    if (ini) guardStart();
    g_hitchMs = optn("log", "hitchms", 25); g_sumSec = std::max(5.0, optn("log", "summarysec", 60)); g_hitchLeft = (int)optn("log", "maxhitchlines", 300);
    g_bud.on = optn("loadingbudget", "enable", 1) && !g_safe; g_bud.fixedMs = optn("loadingbudget", "gamems", 3); g_bud.actorsMs = optn("loadingbudget", "actorsms", 2.5); g_bud.loadMs = optn("loadingbudget", "loadingms", 25);
    g_cap.on = optn("traversalcap", "enable", 0) && !g_safe; g_cap.pct = optn("traversalcap", "percent", 65); g_cap.hold = optn("traversalcap", "holdsec", 1.5); g_cap.busyMB = optn("traversalcap", "busymb", 32);
    g_lim.key = g_safe > 1 ? 0 : (int)strtol(opt("fpslimit", "key", "0x77").c_str(), nullptr, 0);
    { std::string l = opt("fpslimit", "steps", "90,80"); for (size_t a = 0; a < l.size();) { size_t e = l.find(',', a); if (e == std::string::npos) e = l.size(); int f = atoi(l.substr(a, e - a).c_str()); if (f >= 30) g_lim.fps.push_back(f); a = e + 1; } }
    std::string keep = "," + lower(opt("engine", "keep", "")) + ",";
    for (auto& i : g_ini["cvars"]) { std::string v = resolveAuto(i.first, i.second); if (v.empty()) continue; Var x; x.name = i.first; x.value = v; x.keep = keep.find("," + lower(i.first) + ",") != std::string::npos; g_pending.push_back(x); }
    findText();
    if (ini) engineIni(optn("engineini", "enable", 1) && !g_safe);
    if (!ini) { flushLog(); return; }
    if (!iat("USER32.dll", "PeekMessageW", &hkPeek, &g_realPeek)) logf("gancho de quadro: PeekMessageW nao achado, CVars nao serao aplicadas");
    iat("KERNEL32.dll", "TerminateProcess", &hkTerm, &g_realTerm);
    if (!g_safe) {
        if (optn("pacing", "motion", 1) && optn("pacing", "mouse", 1)) iat("USER32.dll", "GetRawInputData", &hkRaw, &g_realRaw);
        if (optn("framelog", "reads", 0)) readInit();
        iat("KERNEL32.dll", "ReadFile", &hkRead, &g_realReadFile);
        if (optn("freeasync", "enable", 1)) {
            g_freeMin = (size_t)(optn("freeasync", "minmb", 2) * 1048576); g_freeMax = (size_t)(optn("freeasync", "maxpendingmb", g_ramMB >= 24000 ? 1024 : 256) * 1048576);
            HANDLE h = CreateThread(nullptr, 0, freeThread, nullptr, 0, nullptr);
            if (h) { CloseHandle(h); if (iat("KERNEL32.dll", "VirtualFree", &hkFree, &g_realVirtualFree)) logf("memoria: blocos de %.0f MB ou mais liberados em 2o plano", g_freeMin / 1048576.0); }
        }
        if (optn("psothreads", "enable", 1)) poolCpus((int)optn("psothreads", "cpus", 0));
        g_hitFile = g_dir + L"TownfallStutterFix.hitches.txt"; DeleteFileW(g_hitFile.c_str()); DeleteFileW((g_dir + L"TownfallStutterFix.hitches.sym.txt").c_str());
        if (optn("profiler", "enable", 0)) {
            g_phLeft = (int)optn("profiler", "phasebursts", 8); g_phFile = g_dir + L"TownfallStutterFix.phase.txt"; DeleteFileW(g_phFile.c_str()); DeleteFileW((g_dir + L"TownfallStutterFix.phase.sym.txt").c_str());
            g_dumpOn = optn("profiler", "cvardump", 1);
            g_profMs = std::max(1.5, optn("profiler", "latems", 2.5)); g_profLeft = (int)optn("profiler", "maxreports", 60);
            g_copy = (uint8_t*)VirtualAlloc(nullptr, STK + PAD, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); g_smp = (Smp*)VirtualAlloc(nullptr, sizeof(Smp) * MAXS, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            HANDLE h = g_copy && g_smp ? CreateThread(nullptr, 0, profiler, nullptr, 0, nullptr) : nullptr; if (h) { CloseHandle(h); logf("diagnostico: anota so entregas atrasadas mais de %.1f ms", g_profMs); }
        }
        if (optn("pacing", "hook", 1)) { g_pace.maxMs = std::min(8.0, std::max(0.5, optn("pacing", "maxms", 1))); g_pace.lead = std::min(0.05, std::max(0.0, optn("pacing", "leadpercent", 2) / 100)); g_pace.on = optn("pacing", "enable", 1); g_pre.on = optn("pacing", "predict", 1); g_pre.maxMs = std::min(6.0, std::max(0.0, optn("pacing", "startms", 3))); g_pres.reserve(4096);
            g_hide.on = optn("hidespikes", "enable", 1); g_hide.ms = std::min(5.0, std::max(0.5, optn("hidespikes", "ms", 1.5))); g_hide.holdMs = optn("hidespikes", "holdms", 1000); { DWORD_PTR pm = 0, sm = 0; GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm); int c = std::max(2, __builtin_popcountll(pm)); double pct = atof(opt("hidespikes", "cpupercent", "auto").c_str()); if (pct <= 0 && c == 8) pct = 56; g_hide.cores = pct > 0 ? c * std::min(95.0, pct) / 100 : 0; } g_hide.key = (int)strtol(opt("hidespikes", "key", "0x76").c_str(), nullptr, 0);
            g_step.on = optn("pacing", "motion", 1); g_mouse.on = g_step.on && optn("pacing", "mouse", 1);
            g_vrrTop = (int)optn("pacing", "screentop", 0);
            g_paceKey = (int)strtol(opt("pacing", "key", "0x78").c_str(), nullptr, 0); g_abKey = (int)strtol(opt("pacing", "testkey", "0x79").c_str(), nullptr, 0); }
        if (optn("framelog", "enable", 1)) {
            g_presMax = (size_t)(optn("framelog", "maxmb", 40) * 1048576); if (g_pace.maxMs > 0) g_presFile = CreateFileW((g_dir + L"TownfallStutterFix.present.bin").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
            g_rec.reserve(4096); g_recMax = (size_t)(optn("framelog", "maxmb", 40) * 1048576);
            g_recFile = CreateFileW((g_dir + L"TownfallStutterFix.frames.bin").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        }
        if (optn("timer", "enable", 1)) { typedef LONG(NTAPI * F)(ULONG, BOOLEAN, PULONG); ULONG c; auto f = (F)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetTimerResolution"); if (f) f(5000, TRUE, &c); }
        if (optn("threads", "processpriority", 1) == 1) SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    }
    g_front = atoi(opt("threads", "foreground", "auto").c_str()); if (g_front <= 0) g_front = g_cpus >= 12 ? 4 : 3; if (!g_safe && ini && g_cpus >= FRONT_MIN && g_front > 2 && g_front <= 6) iat("KERNEL32.dll", "GetCommandLineW", &hkArgs, &g_realArgs);
#ifdef TFIX_TEST
    iat("KERNEL32.dll", "GetCommandLineW", &hkCmd, &g_realCmd);
#endif
    HANDLE h = CreateThread(nullptr, 0, service, nullptr, 0, nullptr); if (h) CloseHandle(h);
}

// ---------------------------------------------------------------- proxy do dsound original
static FARPROC real(int ord) {
    static HMODULE h = [] { wchar_t s[MAX_PATH]; GetSystemDirectoryW(s, MAX_PATH); return LoadLibraryW((std::wstring(s) + L"\\dsound.dll").c_str()); }();
    return h ? GetProcAddress(h, (LPCSTR)(uintptr_t)ord) : nullptr;
}
#define FWD(ord, name, params, args) extern "C" HRESULT WINAPI name params { auto f = (HRESULT(WINAPI*) params)(void*)real(ord); return f ? f args : (HRESULT)0x88780078 /* DSERR_NODRIVER */; }
typedef void* P;
FWD(1, DirectSoundCreate, (P a, P b, P c), (a, b, c))
FWD(2, DirectSoundEnumerateA, (P a, P b), (a, b))
FWD(3, DirectSoundEnumerateW, (P a, P b), (a, b))
extern "C" HRESULT WINAPI DllCanUnloadNow() { return S_FALSE; }
extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID a, REFIID b, LPVOID* c) { auto f = (HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*))(void*)real(5); return f ? f(a, b, c) : CLASS_E_CLASSNOTAVAILABLE; }
FWD(6, DirectSoundCaptureCreate, (P a, P b, P c), (a, b, c))
FWD(7, DirectSoundCaptureEnumerateA, (P a, P b), (a, b))
FWD(8, DirectSoundCaptureEnumerateW, (P a, P b), (a, b))
FWD(9, GetDeviceID, (P a, P b), (a, b))
FWD(10, DirectSoundFullDuplexCreate, (P a, P b, P c, P d, P e, DWORD f_, P g, P h, P i, P j), (a, b, c, d, e, f_, g, h, i, j))
FWD(11, DirectSoundCreate8, (P a, P b, P c), (a, b, c))
FWD(12, DirectSoundCaptureCreate8, (P a, P b, P c), (a, b, c))

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID reserved) {
    if (why == DLL_PROCESS_ATTACH) { g_self = h; g_exe = GetModuleHandleW(nullptr); DisableThreadLibraryCalls(h); start(); }
    else if (why == DLL_PROCESS_DETACH && reserved && g_logFile != INVALID_HANDLE_VALUE) {
        // Saida normal do processo (um crash nao passa por aqui). As outras threads ja morreram: so escreve se a trava estiver livre.
        if (TryAcquireSRWLockExclusive(&g_logLock)) { DWORD w; WriteFile(g_logFile, g_logBuf.data(), (DWORD)g_logBuf.size(), &w, nullptr); WriteFile(g_logFile, "fim: saida normal\r\n", 19, &w, nullptr); }
        if (!g_guard.empty() && GetFileAttributesW(g_guard.c_str()) != INVALID_FILE_ATTRIBUTES) guardWrite(0);
    }
    return TRUE;
}
