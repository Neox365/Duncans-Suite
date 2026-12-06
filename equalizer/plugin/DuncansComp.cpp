// Duncan's Equalizer - Kompressor, Bass-Fuelle, Hoehen-Glanz, Rauschfilter und De-Esser als VST2-Plugin fuer Equalizer APO (laeuft im Windows-Audiodienst, wird von APO geladen).
// Die VST2-Schnittstelle ist hier selbst nachgebaut (reine Binaerschnittstelle), das Steinberg-SDK wird nicht gebraucht.
// Einstellungen: aus der Datei duncans-comp.ini im Ordner config von Equalizer APO (alle 0,5 s geprueft, ein Hintergrund-Thread liest sie);
// ohne Datei gelten die Vorgaben, und die Regler (Parameter 0..6, Wert 0..1) lassen sich auch von einem Host setzen.
#include "CompDsp.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {

struct AEffect;
typedef intptr_t (*Dispatcher)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
typedef void (*ProcessFn)(AEffect*, float**, float**, int32_t);
typedef void (*SetParamFn)(AEffect*, int32_t, float);
typedef float (*GetParamFn)(AEffect*, int32_t);
typedef intptr_t (*HostCallback)(AEffect*, int32_t, int32_t, intptr_t, void*, float);

struct AEffect {
    int32_t magic;
    Dispatcher dispatcher;
    ProcessFn process;
    SetParamFn setParameter;
    GetParamFn getParameter;
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t resvd1, resvd2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void* object;
    void* user;
    int32_t uniqueID, version;
    ProcessFn processReplacing;
    void (*processDoubleReplacing)(AEffect*, double**, double**, int32_t);
    char future[56];
};

constexpr int32_t kMagic = 0x56737450;   // 'VstP'
constexpr int kParams = 12;
// Regler: Wert 0..1 <-> Bereich
struct ParamDef { const char* name; const char* label; double lo, hi; };
const ParamDef kDefs[kParams] = {
    { "Thresh", "dB", -60.0, 0.0 }, { "Ratio", ":1", 1.0, 20.0 }, { "Attack", "ms", 0.5, 200.0 }, { "Release", "ms", 10.0, 2000.0 },
    { "Makeup", "dB", 0.0, 24.0 }, { "Ceiling", "dB", -12.0, 0.0 }, { "Knee", "dB", 0.0, 24.0 }, { "Bass", "", 0.0, 1.0 }, { "Air", "", 0.0, 1.0 }, { "Gate", "dB", -90.0, -20.0 }, { "GateRng", "dB", 0.0, 60.0 }, { "DeEss", "", 0.0, 1.0 },
};

struct Plugin {
    compdsp::Compressor comp;
    compdsp::Gate gate;                        // Rauschfilter (Parameter 9 und 10, ini-Schluessel gate und gaterange): fuer das Mikrofon
    compdsp::DeEsser deess;                    // De-Esser (Parameter 11, ini-Schluessel deess): fuer das Mikrofon
    compdsp::AirExciter air;                   // Hoehen-Glanz (Parameter 8, ini-Schluessel air)
    compdsp::BassEnhancer bass;                // Bass-Fuelle (Parameter 7, ini-Schluessel harm)
    std::atomic<double> v[kParams];            // Parameterwerte im echten Bereich
    std::atomic<unsigned> serial{ 0 };         // zaehlt Aenderungen (damit der Audio-Thread nur bei Bedarf neu rechnet)
    std::atomic<bool> bypass{ false };
    unsigned seen = ~0u;
    std::atomic<bool> stop{ false };
    std::thread watcher;
    wchar_t ini[MAX_PATH] = {};
    FILETIME lastWrite{};
    float sr = 48000.f;
    char progName[24] = "Nachtmodus";
};

double* Defaults()
{
    static double d[kParams];
    const compdsp::Params p;
    d[0] = p.thresholdDb; d[1] = p.ratio; d[2] = p.attackMs; d[3] = p.releaseMs; d[4] = p.makeupDb; d[5] = p.ceilingDb; d[6] = p.kneeDb; d[7] = 0.0; d[8] = 0.0; d[9] = -90.0; d[10] = 0.0; d[11] = 0.0;
    return d;
}

compdsp::Params Current(Plugin* pl)
{
    compdsp::Params p;
    p.thresholdDb = pl->v[0]; p.ratio = pl->v[1]; p.attackMs = pl->v[2]; p.releaseMs = pl->v[3]; p.makeupDb = pl->v[4]; p.ceilingDb = pl->v[5]; p.kneeDb = pl->v[6];
    return compdsp::Clamp(p);
}

void ReadIni(Plugin* pl)
{
    if (!pl->ini[0]) return;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(pl->ini, GetFileExInfoStandard, &fa)) return;
    if (CompareFileTime(&fa.ftLastWriteTime, &pl->lastWrite) == 0) return;
    FILE* f = _wfopen(pl->ini, L"rb");
    if (!f) return;
    pl->lastWrite = fa.ftLastWriteTime;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const double val = std::atof(eq + 1);
        const char* k = line;
        if (!std::strcmp(k, "threshold")) pl->v[0] = val;
        else if (!std::strcmp(k, "ratio")) pl->v[1] = val;
        else if (!std::strcmp(k, "attack")) pl->v[2] = val;
        else if (!std::strcmp(k, "release")) pl->v[3] = val;
        else if (!std::strcmp(k, "makeup")) pl->v[4] = val;
        else if (!std::strcmp(k, "ceiling")) pl->v[5] = val;
        else if (!std::strcmp(k, "knee")) pl->v[6] = val;
        else if (!std::strcmp(k, "harm")) pl->v[7] = val;
        else if (!std::strcmp(k, "air")) pl->v[8] = val;
        else if (!std::strcmp(k, "gate")) pl->v[9] = val;
        else if (!std::strcmp(k, "gaterange")) pl->v[10] = val;
        else if (!std::strcmp(k, "deess")) pl->v[11] = val;
        else if (!std::strcmp(k, "bypass")) pl->bypass = val != 0.0;
    }
    std::fclose(f);
    pl->serial++;
}

void Watch(Plugin* pl)
{
    while (!pl->stop) {
        ReadIni(pl);
        for (int i = 0; i < 5 && !pl->stop; ++i) Sleep(100);
    }
}

void FindIni(Plugin* pl)
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&FindIni), &self)) return;
    wchar_t path[MAX_PATH] = {};
    if (!GetModuleFileNameW(self, path, MAX_PATH)) return;
    wchar_t* s = wcsrchr(path, L'\\');
    if (!s) return;
    const bool mic = _wcsicmp(s + 1, L"DuncansMic.dll") == 0;     // die Kopie fuer das Mikrofon liest ihre eigene Einstellungsdatei
    *s = 0;                                          // ...\VSTPlugins
    s = wcsrchr(path, L'\\');
    if (!s) return;
    *s = 0;                                          // ...\EqualizerAPO
    if (wcslen(path) + 30 < MAX_PATH) { wcscpy(pl->ini, path); wcscat(pl->ini, mic ? L"\\config\\duncans-mic.ini" : L"\\config\\duncans-comp.ini"); }
}

Plugin* P(AEffect* e) { return static_cast<Plugin*>(e->object); }

void Sync(Plugin* pl)
{
    const unsigned s = pl->serial.load();
    if (s != pl->seen) { pl->seen = s; pl->comp.SetParams(Current(pl)); pl->bass.SetAmount(pl->v[7]); pl->air.SetAmount(pl->v[8]); pl->gate.SetParams(pl->v[9], pl->v[10]); pl->deess.SetAmount(pl->v[11]); }
}

void ProcessReplacing(AEffect* e, float** in, float** out, int32_t n)
{
    Plugin* pl = P(e);
    Sync(pl);
    const int ch = e->numOutputs;
    for (int c = 0; c < ch; ++c)
        if (out[c] != in[c]) std::memcpy(out[c], in[c], static_cast<size_t>(n) * sizeof(float));
    pl->gate.Process(out[0], ch > 1 ? out[1] : nullptr, n);                 // Mikrofon: erst Rauschfilter und De-Esser
    pl->deess.Process(out[0], ch > 1 ? out[1] : nullptr, n);
    pl->bass.Process(out[0], ch > 1 ? out[1] : nullptr, n);
    pl->air.Process(out[0], ch > 1 ? out[1] : nullptr, n);                 // erst die Bass-Fuelle (Menge 0 = nichts), dann der Kompressor mit Begrenzer
    if (!pl->bypass) pl->comp.Process(out[0], ch > 1 ? out[1] : nullptr, n);
}

void ProcessLegacy(AEffect* e, float** in, float** out, int32_t n)     // addiert (alte Schnittstelle), wird von APO nicht benutzt
{
    float* tmpL = new float[static_cast<size_t>(n)]; float* tmpR = new float[static_cast<size_t>(n)];
    float* o[2] = { tmpL, tmpR };
    ProcessReplacing(e, in, o, n);
    for (int i = 0; i < n; ++i) { out[0][i] += tmpL[i]; out[1][i] += tmpR[i]; }
    delete[] tmpL; delete[] tmpR;
}

void SetParam(AEffect* e, int32_t i, float x)
{
    if (i < 0 || i >= kParams) return;
    const double t = std::clamp(static_cast<double>(x), 0.0, 1.0);
    P(e)->v[i] = kDefs[i].lo + t * (kDefs[i].hi - kDefs[i].lo);
    P(e)->serial++;
}

float GetParam(AEffect* e, int32_t i)
{
    if (i < 0 || i >= kParams) return 0.f;
    return static_cast<float>((std::clamp(P(e)->v[i].load(), kDefs[i].lo, kDefs[i].hi) - kDefs[i].lo) / (kDefs[i].hi - kDefs[i].lo));
}

void PutStr(void* dst, const char* s, size_t cap) { std::snprintf(static_cast<char*>(dst), cap, "%s", s); }

intptr_t Dispatch(AEffect* e, int32_t op, int32_t index, intptr_t value, void* ptr, float opt)
{
    Plugin* pl = P(e);
    switch (op) {
    case 0:   // open
        FindIni(pl);
        pl->stop = false;
        if (pl->ini[0] && !pl->watcher.joinable()) { ReadIni(pl); pl->watcher = std::thread(Watch, pl); }
        return 0;
    case 1:   // close
        pl->stop = true;
        if (pl->watcher.joinable()) pl->watcher.join();
        delete pl;
        e->object = nullptr;
        delete e;
        return 0;
    case 3: return 0;                                         // Programm lesen
    case 4: return 0;
    case 5: PutStr(ptr, pl->progName, 24); return 1;
    case 6: if (index >= 0 && index < kParams) PutStr(ptr, kDefs[index].label, 8); return 0;
    case 7: if (index >= 0 && index < kParams) { char b[24]; std::snprintf(b, sizeof b, "%.1f", pl->v[index].load()); PutStr(ptr, b, 8); } return 0;
    case 8: if (index >= 0 && index < kParams) PutStr(ptr, kDefs[index].name, 8); return 0;
    case 10: pl->sr = opt; pl->comp.SetSampleRate(opt); pl->comp.Reset(); pl->bass.SetSampleRate(opt); pl->bass.Reset(); pl->air.SetSampleRate(opt); pl->air.Reset(); pl->gate.SetSampleRate(opt); pl->gate.Reset(); pl->deess.SetSampleRate(opt); pl->deess.Reset(); pl->seen = ~0u; return 0;
    case 12: if (value) { pl->comp.Reset(); pl->bass.Reset(); pl->air.Reset(); pl->gate.Reset(); pl->deess.Reset(); pl->seen = ~0u; } return 0;      // Ein/Aus
    case 26: return 1;                                        // Parameter automatisierbar
    case 35: return 1;                                        // Kategorie: Effekt
    case 45: PutStr(ptr, "Duncans Klangwerkzeuge", 32); return 1;
    case 47: PutStr(ptr, "Duncan", 32); return 1;
    case 48: PutStr(ptr, "Duncans Kompressor", 32); return 1;
    case 49: return 1000;
    case 51: return 0;                                        // canDo: nichts Besonderes
    case 58: return 2400;                                     // VST 2.4
    default: return 0;
    }
}

}  // namespace

extern "C" __declspec(dllexport) AEffect* VSTPluginMain(HostCallback)
{
    AEffect* e = new AEffect();
    std::memset(e, 0, sizeof *e);
    Plugin* pl = new Plugin();
    const double* d = Defaults();
    for (int i = 0; i < kParams; ++i) pl->v[i] = d[i];
    pl->comp.SetSampleRate(48000.0);
    pl->bass.SetSampleRate(48000.0);
    pl->air.SetSampleRate(48000.0);
    pl->gate.SetSampleRate(48000.0);
    pl->deess.SetSampleRate(48000.0);
    pl->comp.SetParams(Current(pl));
    pl->seen = pl->serial.load();
    e->magic = kMagic;
    e->dispatcher = Dispatch;
    e->process = ProcessLegacy;
    e->setParameter = SetParam;
    e->getParameter = GetParam;
    e->numPrograms = 1;
    e->numParams = kParams;
    e->numInputs = 2;
    e->numOutputs = 2;
    e->flags = 1 << 4;                    // effFlagsCanReplacing
    e->uniqueID = 0x44434F4D;             // 'DCOM'
    e->version = 1003;
    e->object = pl;
    e->processReplacing = ProcessReplacing;
    return e;
}
