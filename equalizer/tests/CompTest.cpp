#include <string>
// Test des Kompressors (Nachtmodus): Signalverarbeitung und das Plugin als DLL (VST2-Schnittstelle).
// g++ -std=c++17 -I../plugin CompTest.cpp -o CompTest.exe -static     Aufruf: CompTest.exe [Pfad zu DuncansComp.dll]
#include "CompDsp.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if (!(c)) { ++g_fail; std::printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while (0)

using namespace compdsp;

static double PeakDb(const std::vector<float>& v, size_t a, size_t b)
{
    double m = 1e-9;
    for (size_t i = a; i < b && i < v.size(); ++i) m = std::max(m, static_cast<double>(std::fabs(v[i])));
    return 20.0 * std::log10(m);
}

static std::vector<float> Sine(double amp, double sec, double fs, double f = 440.0)
{
    std::vector<float> v(static_cast<size_t>(sec * fs));
    for (size_t i = 0; i < v.size(); ++i) v[i] = static_cast<float>(amp * std::sin(2.0 * 3.14159265358979 * f * static_cast<double>(i) / fs));
    return v;
}

// Plugin-Schnittstelle (nur das Noetigste, gleiche Anordnung wie im Plugin)
struct AEffect;
typedef intptr_t (*Dispatcher)(AEffect*, int32_t, int32_t, intptr_t, void*, float);
struct AEffect {
    int32_t magic; Dispatcher dispatcher; void* process; void (*setParameter)(AEffect*, int32_t, float); float (*getParameter)(AEffect*, int32_t);
    int32_t numPrograms, numParams, numInputs, numOutputs, flags; intptr_t r1, r2; int32_t d, q, oq; float io; void* obj; void* user; int32_t id, ver;
    void (*processReplacing)(AEffect*, float**, float**, int32_t); void* dbl; char future[56];
};

int main(int argc, char** argv)
{
    const double fs = 48000.0;
    {   // Kennlinie
        Params p; p.thresholdDb = -20; p.ratio = 4; p.kneeDb = 0;
        CHECK(std::fabs(Curve(-30, p) - -30) < 1e-9);               // unter der Schwelle unveraendert
        CHECK(std::fabs(Curve(-8, p) - -17) < 1e-9);                // 12 dB darueber -> 3 dB
        p.kneeDb = 8; CHECK(Curve(-20, p) < -20 && Curve(-20, p) > -21);   // im Knie weich
        CHECK(Clamp(Params{ -99, 99, 0, 0, 99, 5, 99 }).ratio == 20.0 && Clamp(Params{ -99, 99, 0, 0, 99, 5, 99 }).ceilingDb == 0.0);
    }
    {   // laut/leise werden angeglichen
        Params p; p.thresholdDb = -30; p.ratio = 4; p.attackMs = 5; p.releaseMs = 200; p.makeupDb = 6; p.kneeDb = 6;
        Compressor c; c.SetSampleRate(fs); c.SetParams(p);
        std::vector<float> loud = Sine(0.7, 2.0, fs), quiet = Sine(0.03, 2.0, fs);
        std::vector<float> sig = loud; sig.insert(sig.end(), quiet.begin(), quiet.end());
        const double before = PeakDb(sig, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(sig, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
        std::vector<float> out = sig;
        c.Process(out.data(), out.data(), static_cast<int>(out.size()));
        const double after = PeakDb(out, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(out, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
        std::printf("Abstand laut/leise: vorher %.1f dB, nachher %.1f dB\n", before, after);
        CHECK(before > 25.0 && after < before - 12.0 && after > 0.0);
        CHECK(PeakDb(out, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs)) > PeakDb(sig, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs)) + 3.0);   // Leises wird lauter
    }
    {   // Begrenzer: auch ein lauter Knall geht nie ueber die Decke, Stereo bleibt gekoppelt
        Params p; p.thresholdDb = -40; p.ratio = 2; p.makeupDb = 24; p.ceilingDb = -3; p.attackMs = 50;
        Compressor c; c.SetSampleRate(fs); c.SetParams(p);
        std::vector<float> l = Sine(0.05, 0.5, fs), burst = Sine(1.0, 0.2, fs, 220.0), r;
        l.insert(l.end(), burst.begin(), burst.end()); r = l;
        for (float& x : r) x *= 0.5f;
        c.Process(l.data(), r.data(), static_cast<int>(l.size()));
        const double ceil = std::pow(10.0, -3.0 / 20.0);
        double mx = 0, ratioErr = 0;
        for (size_t i = 0; i < l.size(); ++i) { mx = std::max(mx, std::max<double>(std::fabs(l[i]), std::fabs(r[i]))); if (std::fabs(l[i]) > 0.01) ratioErr = std::max(ratioErr, std::fabs(r[i] / l[i] - 0.5)); }
        std::printf("hoechste Spitze %.3f (Decke %.3f)\n", mx, ceil);
        CHECK(mx <= ceil + 1e-6);
        CHECK(ratioErr < 0.02);
    }
    {   // Ruhe und Stille bleiben Stille, keine NaN
        Compressor c; c.SetSampleRate(fs); std::vector<float> z(4800, 0.f); c.Process(z.data(), z.data(), 4800);
        bool ok = true; for (float x : z) if (!(x == x) || x != 0.f) ok = false; CHECK(ok);
    }
    if (argc > 1) {   // das Plugin selbst
        HMODULE m = LoadLibraryA(argv[1]);
        CHECK(m != nullptr);
        if (m) {
            typedef AEffect* (*Main)(void*);
            Main f = reinterpret_cast<Main>(GetProcAddress(m, "VSTPluginMain"));
            CHECK(f != nullptr);
            AEffect* e = f ? f(nullptr) : nullptr;
            CHECK(e && e->magic == 0x56737450 && e->numInputs == 2 && e->numOutputs == 2 && e->numParams == 7 && (e->flags & 16));
            if (e) {
                e->dispatcher(e, 0, 0, 0, nullptr, 0);
                e->dispatcher(e, 10, 0, 0, nullptr, static_cast<float>(fs));
                char nm[64] = {};
                e->dispatcher(e, 8, 0, 0, nm, 0);
                CHECK(std::string(nm) == "Thresh");
                CHECK(e->dispatcher(e, 58, 0, 0, nullptr, 0) == 2400);
                e->setParameter(e, 0, 0.5f);       // Threshold -30 dB
                e->setParameter(e, 1, 0.1578947f); // Ratio 4
                e->setParameter(e, 2, 0.0248f);    // Attack ~5 ms
                e->setParameter(e, 4, 0.25f);      // Makeup 6 dB
                CHECK(std::fabs(e->getParameter(e, 0) - 0.5f) < 1e-4f);
                std::vector<float> loud = Sine(0.7, 2.0, fs), quiet = Sine(0.03, 2.0, fs);
                std::vector<float> in = loud; in.insert(in.end(), quiet.begin(), quiet.end());
                std::vector<float> out(in.size()), in2 = in, out2(in.size());
                float* pin[2] = { in.data(), in2.data() }; float* pout[2] = { out.data(), out2.data() };
                for (size_t off = 0; off < in.size(); off += 512) {       // in Bloecken wie ein Audiodienst
                    const int n = static_cast<int>(std::min<size_t>(512, in.size() - off));
                    float* bi[2] = { pin[0] + off, pin[1] + off }; float* bo[2] = { pout[0] + off, pout[1] + off };
                    e->processReplacing(e, bi, bo, n);
                }
                const double before = PeakDb(in, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(in, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
                const double after = PeakDb(out, static_cast<size_t>(1.5 * fs), static_cast<size_t>(2.0 * fs)) - PeakDb(out, static_cast<size_t>(3.5 * fs), static_cast<size_t>(4.0 * fs));
                std::printf("Plugin: Abstand laut/leise vorher %.1f dB, nachher %.1f dB\n", before, after);
                CHECK(after < before - 10.0);
                e->dispatcher(e, 1, 0, 0, nullptr, 0);
            }
            FreeLibrary(m);
        }
    }
    std::printf("%d Pruefungen, %d Fehler\n", g_n, g_fail);
    return g_fail ? 1 : 0;
}
